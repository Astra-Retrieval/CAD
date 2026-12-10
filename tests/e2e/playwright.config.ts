import { defineConfig, devices } from '@playwright/test';

const port = process.env.ASTRA_E2E_PORT ?? '47443';
const baseURL = `https://127.0.0.1:${port}`;

// One UI, three engines (milestone M0 acceptance). ASTRA_E2E_BROWSERS limits
// the run to the engines installed on the machine, for example "chromium".
const wanted = (process.env.ASTRA_E2E_BROWSERS ?? 'chromium,firefox,webkit').split(',');
const all = [
  { name: 'chromium', use: { ...devices['Desktop Chrome'] } },
  { name: 'firefox', use: { ...devices['Desktop Firefox'] } },
  { name: 'webkit', use: { ...devices['Desktop Safari'] } },
];

export default defineConfig({
  testDir: './specs',
  outputDir: '../../build/e2e/results',
  fullyParallel: false,
  workers: 1,
  forbidOnly: true,
  retries: 0,
  reporter: [['list']],
  timeout: 30_000,
  use: {
    baseURL,
    // The test server uses a throwaway self-signed certificate.
    ignoreHTTPSErrors: true,
    viewport: { width: 1000, height: 700 },
  },
  projects: all.filter((p) => wanted.includes(p.name)),
  webServer: {
    command: 'node serve.mjs',
    url: `${baseURL}/healthz`,
    ignoreHTTPSErrors: true,
    reuseExistingServer: false,
    timeout: 20_000,
  },
});
