import { test } from 'node:test';
import assert from 'node:assert/strict';
import { parseConf, runSession } from '../scripts/remote-update-lib.mjs';

const IMAGE = new File([new Uint8Array([0xe9, ...new Array(2999).fill(7)])], 'image.bin');

function device({ firmware = '0.4.7', rssi = -70, install = 'updated', boots = 'valid', keepsMap = true } = {}) {
  const d = {
    firmware,
    calls: [],
    received: 0,
    config: { alarm_rise_c: 0 },
    map: [{ point: 1, rom: 'A', height_cm: 100 }],
  };
  const boot = () => {
    if (boots === 'valid') d.firmware = '0.5.0';
    if (!keepsMap) d.map = [];
  };
  d.request = async (method, path, { form } = {}) => {
    d.calls.push(method + ' ' + path);
    switch (path) {
      case '/api/diag':
        return { firmware: d.firmware, wifi: { rssi }, battery_mv: 4000, esp: { app_state: 'valid' }, rom_map: d.map };
      case '/api/update/install':
        assert.equal(form.version, '0.5.0');
        if (install === 'updated') boot();
        return { result: install, message: '' };
      case '/api/ota/begin':
        return { chunk: 1440, next: 0 };
      case '/api/ota/chunk':
        assert.equal(form.off, d.received);
        d.received += (form.d.length * 3) >> 2;
        return { next: d.received };
      case '/api/ota/finish':
        boot();
        return {};
      case '/api/config':
        if (method === 'POST') Object.assign(d.config, form);
        return { config: d.config };
      default:
        return {};
    }
  };
  return d;
}
const options = { version: '0.5.0', settings: { alarm_rise_c: '2' }, minRssi: -88, image: async () => IMAGE };

test('installs from the manifest and applies the settings', async () => {
  const d = device();
  assert.equal(await runSession(d.request, options), 'done');
  assert.equal(d.config.alarm_rise_c, '2');
  assert.ok(!d.calls.includes('POST /api/ota/begin'));
});

test('a weak or unknown signal changes nothing', async () => {
  for (const rssi of [-93, 0, undefined]) {
    const d = device({ rssi: rssi ?? null });
    assert.equal(await runSession(d.request, options), 'weak');
    assert.deepEqual(d.calls, ['GET /api/diag']);
  }
});

test('sends the image in chunks when the device cannot download it', async () => {
  const d = device({ install: 'failed' });
  assert.equal(await runSession(d.request, options), 'done');
  assert.equal(d.received, IMAGE.size);
});

test('can skip the download and send chunks at once', async () => {
  const d = device();
  assert.equal(await runSession(d.request, { ...options, download: false }), 'done');
  assert.ok(!d.calls.includes('POST /api/update/install'));
  assert.equal(d.received, IMAGE.size);
});

test('without an image a failed download ends the attempt', async () => {
  const d = device({ install: 'failed' });
  assert.equal(await runSession(d.request, { ...options, image: undefined }), 'failed');
  assert.ok(!d.calls.includes('POST /api/ota/begin'));
  assert.equal(d.config.alarm_rise_c, 0);
});

test('a rollback or a changed sensor map leaves the settings alone', async () => {
  for (const d of [device({ boots: 'rollback' }), device({ keepsMap: false })]) {
    assert.equal(await runSession(d.request, options), 'failed');
    assert.equal(d.config.alarm_rise_c, 0);
  }
});

test('an updated device only gets the settings, also with a weak signal', async () => {
  const d = device({ firmware: '0.5.0', rssi: -93 });
  assert.equal(await runSession(d.request, options), 'done');
  assert.ok(!d.calls.includes('POST /api/update/install'));
});

test('reads device.conf without comments and empty values', () => {
  assert.deepEqual(parseConf('# a=1\nurl=x?a=b\n\nempty=\n key = v \n'), { url: 'x?a=b', key: 'v' });
});
