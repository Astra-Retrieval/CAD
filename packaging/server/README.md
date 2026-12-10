# Astra CAD server (self-hosted)

This archive contains the CAD core, the OCCT shared libraries it loads from
`lib/`, the browser UI in `ui/`, and licence notices in `licenses/`.

## Run

```bash
umask 077
openssl rand -hex 32 > access-token        # the access token users type in
./astracad-core server \
  --bind 0.0.0.0 --port 8443 \
  --tls-cert /path/to/fullchain.pem --tls-key /path/to/privkey.pem \
  --token-file ./access-token --static-dir ./ui
```

- TLS is mandatory on any address other than loopback; the server refuses to
  start without a certificate and key. Certificates are yours to supply (an
  internal certificate authority or any free one works).
- The token file must be readable only by the service account (mode 0600).
- Milestone M0 authenticates with this single access token. Accounts, roles,
  and audit arrive in milestone M1 and replace it.
- Nothing in this archive contacts the internet.

## Replace the OCCT libraries (LGPL)

OCCT is dynamically linked. To use your own build of the same OCCT version,
replace the files in `lib/`. The core finds them through its run path
(`$ORIGIN/lib`).

## Container (optional)

`Containerfile` builds a minimal image with Podman or Docker. No registry or
hosting service is required; build and run it on your own machine.

## systemd (optional)

`astracad-server.service` is a hardened unit file. Adjust the paths, then:

```bash
sudo cp astracad-server.service /etc/systemd/system/
sudo systemctl enable --now astracad-server
```
