// Milestone M0 acceptance, browser side: the UI served by the core in server
// mode over TLS shows the OCCT-tessellated cube, and the cube can be orbited.
import { readFileSync } from 'node:fs';
import { dirname, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { expect, test, type Page } from '@playwright/test';

const tokenPath = resolve(dirname(fileURLToPath(import.meta.url)), '../../../build/e2e/token');
const token = (): string => readFileSync(tokenPath, 'utf8').trim();

async function connect(page: Page): Promise<void> {
  await page.goto('/');
  await page.getByLabel('Access token').fill(token());
  await page.getByRole('button', { name: 'Connect' }).click();
  await expect(page.getByTestId('status')).toHaveText('Ready');
}

// Fraction of viewport pixels that differ from the background colour, measured
// on a real screenshot so it reflects what a user sees.
async function litFraction(page: Page): Promise<number> {
  const shot = await page.getByTestId('viewport').screenshot();
  return page.evaluate(async (bytes) => {
    const bitmap = await createImageBitmap(new Blob([new Uint8Array(bytes)], { type: 'image/png' }));
    const canvas = new OffscreenCanvas(bitmap.width, bitmap.height);
    const ctx = canvas.getContext('2d');
    if (!ctx) throw new Error('no 2D context');
    ctx.drawImage(bitmap, 0, 0);
    const { data } = ctx.getImageData(0, 0, bitmap.width, bitmap.height);
    const [r0, g0, b0] = [data[0], data[1], data[2]];
    let lit = 0;
    for (let i = 0; i < data.length; i += 4) {
      if (Math.abs(data[i] - r0) + Math.abs(data[i + 1] - g0) + Math.abs(data[i + 2] - b0) > 24) lit++;
    }
    return lit / (data.length / 4);
  }, [...shot]);
}

test('the cube is shown, reports the core and kernel versions, and can be orbited', async ({ page }) => {
  await connect(page);
  await expect(page.getByTestId('mode')).toHaveText(/^server · core \d+\.\d+\.\d+ · OCCT \d+\.\d+\.\d+$/);

  const viewport = page.getByTestId('viewport');
  await expect.poll(() => litFraction(page)).toBeGreaterThan(0.08);
  const before = await viewport.screenshot();

  const box = await viewport.boundingBox();
  if (!box) throw new Error('viewport has no layout box');
  const cx = box.x + box.width / 2;
  const cy = box.y + box.height / 2;
  await page.mouse.move(cx, cy);
  await page.mouse.down({ button: 'middle' });
  await page.mouse.move(cx + 180, cy + 60, { steps: 8 });
  await page.mouse.up({ button: 'middle' });

  await expect.poll(async () => (await viewport.screenshot()).equals(before)).toBe(false);
  expect(await litFraction(page)).toBeGreaterThan(0.08);
});

test('hovering the cube reports a face identifier, and empty space reports none', async ({ page }) => {
  await connect(page);
  const viewport = page.getByTestId('viewport');
  await expect.poll(() => litFraction(page)).toBeGreaterThan(0.08);
  const box = await viewport.boundingBox();
  if (!box) throw new Error('viewport has no layout box');

  await page.mouse.move(box.x + box.width / 2, box.y + box.height / 2 - 60);
  await expect(page.getByTestId('hover')).toHaveText(/^face \d+$/);

  await page.mouse.move(box.x + 12, box.y + 12);
  await expect(page.getByTestId('hover')).toHaveText('');
});

test('every request stays on the serving origin and nothing violates the content security policy', async ({ page, baseURL }) => {
  const origins = new Set<string>();
  const problems: string[] = [];
  page.on('request', (r) => origins.add(new URL(r.url()).origin));
  page.on('websocket', (ws) => origins.add(new URL(ws.url()).origin.replace(/^wss:/, 'https:')));
  page.on('console', (m) => {
    if (m.type() === 'error') problems.push(m.text());
  });
  page.on('pageerror', (e) => problems.push(e.message));

  await connect(page);
  await expect.poll(() => litFraction(page)).toBeGreaterThan(0.08);

  expect([...origins]).toEqual([baseURL]);
  expect(problems).toEqual([]);
});

test('the document is served with the full security header set', async ({ request }) => {
  const response = await request.get('/');
  expect(response.status()).toBe(200);
  const h = response.headers();
  const csp = h['content-security-policy'] ?? '';
  expect(csp).toContain("default-src 'none'");
  expect(csp).toContain("script-src 'self'");
  expect(csp).not.toContain("'unsafe-inline'");
  expect(csp).not.toContain("'unsafe-eval'");
  expect(csp).toContain("frame-ancestors 'none'");
  expect(h['strict-transport-security']).toMatch(/max-age=\d+/);
  expect(h['x-content-type-options']).toBe('nosniff');
  expect(h['cross-origin-embedder-policy']).toBe('require-corp');
  expect(h['referrer-policy']).toBe('no-referrer');
  expect(h['cross-origin-opener-policy']).toBe('same-origin');
  expect(h['cross-origin-resource-policy']).toBe('same-origin');
  expect(h['permissions-policy']).toBeTruthy();
});

test('negative: a wrong access token is refused and no model is shown', async ({ page }) => {
  await page.goto('/');
  await page.getByLabel('Access token').fill('0'.repeat(64));
  await page.getByRole('button', { name: 'Connect' }).click();
  await expect(page.getByRole('alert')).toBeVisible();
  await expect(page.getByTestId('status')).toHaveText('Not connected');
  await expect(page.getByTestId('mode')).toHaveText('');
  await expect(page.getByLabel('Access token')).toBeVisible();
});

test('negative: a malformed access token is rejected before any connection is made', async ({ page }) => {
  let sockets = 0;
  page.on('websocket', () => sockets++);
  await page.goto('/');
  await page.getByLabel('Access token').fill('not-a-token');
  await page.getByRole('button', { name: 'Connect' }).click();
  await expect(page.getByRole('alert')).toHaveText('The access token must be 64 hexadecimal characters.');
  expect(sockets).toBe(0);
});
