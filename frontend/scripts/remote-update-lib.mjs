// One remote session of the unattended update (see remote-update.mjs).
import { uploadFirmware } from '../src/lib/ota-upload.js';

const INSTALL_TIMEOUT_MS = 15 * 60 * 1000; // the reply comes after the download
const VALID_TRIES = 24;

export function parseConf(text) {
  const values = {};
  for (const raw of text.split('\n')) {
    const line = raw.trim();
    const eq = line.indexOf('=');
    if (!line || line.startsWith('#') || eq < 1) continue;
    const value = line.slice(eq + 1).trim();
    if (value) values[line.slice(0, eq).trim()] = value;
  }
  return values;
}

const describe = (d) => `firmware ${d.firmware}, RSSI ${d.wifi?.rssi} dBm, battery ${d.battery_mv} mV`;
const mapKey = (d) => JSON.stringify(d.rom_map.map((e) => [e.point, e.rom, e.height_cm]).sort((a, b) => a[0] - b[0]));

/**
 * Installs `version` and applies `settings` over an online tunnel.
 * @param {(method: string, path: string, options?: object) => Promise<any>} request
 * `download: false` skips the device's own download from the manifest.
 * Without `image` a failed download is not followed by a chunked upload.
 * @returns {Promise<'done'|'weak'|'failed'>} 'weak': nothing was changed
 */
export async function runSession(
  request,
  {
    version,
    settings = {},
    minRssi,
    image,
    download = true,
    log = () => {},
    sleep = (ms) => new Promise((r) => setTimeout(r, ms)),
  },
) {
  const before = await request('GET', '/api/diag');
  log(describe(before));
  let after = before;
  if (before.firmware !== version) {
    const rssi = before.wifi?.rssi;
    if (!(rssi < 0 && rssi >= minRssi)) {
      log(`signal below ${minRssi} dBm: not installing`);
      return 'weak';
    }
    await request('POST', '/api/remote/extend', { form: { minutes: 60 } });
    let installed = false;
    if (download) {
      const r = await request('POST', '/api/update/install', {
        form: { version },
        timeoutOverride: INSTALL_TIMEOUT_MS,
      });
      log(`install from the manifest: ${r.result} ${r.message}`);
      installed = r.result === 'updated';
    }
    if (!installed) {
      if (!image) return 'failed';
      // No time limit for the whole transfer here, unlike the device's own
      // download (150 s): the way to go on a slow link.
      const file = await image();
      let shown = 0;
      await uploadFirmware(
        file,
        {
          otaBegin: (form) => request('POST', '/api/ota/begin', { form }),
          getOta: () => request('GET', '/api/ota', { reconnect: true }),
          otaChunk: (form) => request('POST', '/api/ota/chunk', { form }),
          otaFinish: (form) => request('POST', '/api/ota/finish', { form, timeoutOverride: 180000 }),
          otaAbort: () => request('POST', '/api/ota/abort'),
        },
        {
          onProgress: ({ percent }) => {
            if (percent >= shown) log(`sent ${Math.floor(percent)}%`);
            while (shown <= percent) shown += 10;
          },
        },
      );
    }
    for (let i = 0; i < VALID_TRIES; i++) {
      after = await request('GET', '/api/diag', { reconnect: true });
      if (after.firmware !== version || after.esp?.app_state === 'valid') break;
      await sleep(5000);
    }
    log(describe(after));
    if (after.firmware !== version || after.esp?.app_state !== 'valid') {
      log(`not running as valid ${version}: ${after.esp?.app_state}`);
      return 'failed';
    }
    if (mapKey(after) !== mapKey(before)) {
      log('sensor map changed after the update');
      return 'failed';
    }
  }
  if (Object.keys(settings).length) {
    await request('POST', '/api/config', { form: settings });
    const reply = await request('GET', '/api/config');
    const config = reply.config ?? reply;
    const wrong = Object.keys(settings).filter((k) => String(config[k]) !== String(settings[k]));
    if (wrong.length) {
      log('settings not applied: ' + wrong.join(', '));
      return 'failed';
    }
    log('settings applied: ' + new URLSearchParams(settings));
  }
  return 'done';
}
