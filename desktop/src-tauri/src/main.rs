// Astra CAD desktop shell (ARCHITECTURE.md 4.2).
//
// Responsibilities, and nothing more:
//   1. Generate a 32-byte session token from the OS CSPRNG.
//   2. Launch the CAD core as a sidecar and hand it the token on stdin
//      (never argv or the environment, which other processes can read).
//   3. Read the loopback port the core chose from its stdout.
//   4. Give the webview the port and token through one IPC command.
//   5. Keep the core's stdin open for the life of the app: when the shell
//      exits for any reason the pipe closes and the core shuts itself down.
//
// The shell contains no updater, no telemetry, and makes no network calls.
#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

use std::io::{BufRead, BufReader, Write};
use std::path::PathBuf;
use std::process::{Child, ChildStdin, Command, Stdio};
use std::sync::Mutex;

use serde::Serialize;
use tauri::{Manager, RunEvent};

#[derive(Clone, Serialize)]
struct ConnectionInfo {
    port: u16,
    token: String,
}

struct Core {
    info: ConnectionInfo,
    child: Mutex<Option<Child>>,
    // Held only to keep the pipe open; closing it tells the core to exit.
    _stdin: Mutex<Option<ChildStdin>>,
}

fn hex(bytes: &[u8]) -> String {
    const DIGITS: &[u8; 16] = b"0123456789abcdef";
    let mut out = String::with_capacity(bytes.len() * 2);
    for b in bytes {
        out.push(DIGITS[(b >> 4) as usize] as char);
        out.push(DIGITS[(b & 0x0f) as usize] as char);
    }
    out
}

fn core_binary_name() -> &'static str {
    if cfg!(windows) {
        "astracad-core.exe"
    } else {
        "astracad-core"
    }
}

fn locate_core(app: &tauri::App) -> Result<PathBuf, String> {
    // Development builds may point at a locally built core. Release builds
    // never honour the override, so the environment cannot substitute a
    // different binary (SECURITY.md D-S3).
    #[cfg(debug_assertions)]
    if let Ok(path) = std::env::var("ASTRA_CORE_PATH") {
        return Ok(PathBuf::from(path));
    }
    let dir = app
        .path()
        .resource_dir()
        .map_err(|_| "The application resources could not be located.".to_string())?;
    let path = dir.join("core").join(core_binary_name());
    if path.is_file() {
        Ok(path)
    } else {
        Err("The CAD core is missing from this installation.".to_string())
    }
}

fn start_core(app: &tauri::App) -> Result<Core, String> {
    let mut raw = [0u8; 32];
    getrandom::fill(&mut raw).map_err(|_| "No secure random source is available.".to_string())?;
    let token = hex(&raw);

    let path = locate_core(app)?;
    let mut child = Command::new(&path)
        .arg("sidecar")
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::null())
        .spawn()
        .map_err(|_| "The CAD core could not be started.".to_string())?;

    let mut stdin = child.stdin.take().ok_or("The CAD core could not be started.")?;
    stdin
        .write_all(format!("{token}\n").as_bytes())
        .and_then(|_| stdin.flush())
        .map_err(|_| "The CAD core did not accept the session token.".to_string())?;

    let stdout = child.stdout.take().ok_or("The CAD core could not be started.")?;
    let mut line = String::new();
    BufReader::new(stdout)
        .read_line(&mut line)
        .map_err(|_| "The CAD core did not report its port.".to_string())?;
    let port = serde_json::from_str::<serde_json::Value>(line.trim())
        .ok()
        .and_then(|v| v.get("port").and_then(|p| p.as_u64()))
        .and_then(|p| u16::try_from(p).ok())
        .filter(|p| *p != 0)
        .ok_or_else(|| {
            let _ = child.kill();
            "The CAD core did not report its port.".to_string()
        })?;

    Ok(Core {
        info: ConnectionInfo { port, token },
        child: Mutex::new(Some(child)),
        _stdin: Mutex::new(Some(stdin)),
    })
}

#[tauri::command]
fn connection_info(core: tauri::State<'_, Result<Core, String>>) -> Result<ConnectionInfo, String> {
    match core.inner() {
        Ok(core) => Ok(core.info.clone()),
        Err(message) => Err(message.clone()),
    }
}

fn main() {
    let app = tauri::Builder::default()
        .setup(|app| {
            // A start-up failure is reported in the UI rather than aborting, so
            // the user sees a clear message instead of a window that never opens.
            let core = start_core(app);
            app.manage(core);
            Ok(())
        })
        .invoke_handler(tauri::generate_handler![connection_info])
        .build(tauri::generate_context!())
        .expect("failed to start the desktop shell");

    app.run(|handle, event| {
        if let RunEvent::Exit = event {
            if let Some(Ok(core)) = handle.try_state::<Result<Core, String>>().map(|s| s.inner()) {
                if let Ok(mut stdin) = core._stdin.lock() {
                    stdin.take(); // closes the pipe: the core exits on its own
                }
                if let Ok(mut child) = core.child.lock() {
                    if let Some(mut c) = child.take() {
                        let _ = c.kill();
                        let _ = c.wait();
                    }
                }
            }
        }
    });
}
