// Unattended update of a sleeping device over the internet (MQTT tunnel).
// Queues a TalkBack wake command, waits for the session, installs the
// published release and applies settings. A weak Wi-Fi signal at the device
// ends the session at once and is tried again later.
//
//   node frontend/scripts/remote-update.mjs --version 0.5.0 \
//     --set alarm_rise_c=2 --set alarm_rise_h=72 [--min-rssi=-88] [--once] [--check]
//     [--via=download|chunks]
//
// By default the device downloads the image and, if that fails, gets it in
// chunks through the tunnel; --via allows only one way. --once: one session.
// --check only reports the state of the device. Credentials come from
// config/device.conf and are never printed. Ctrl+C withdraws the wake command.
import { readFileSync } from 'node:fs';
import { parseArgs } from 'node:util';
import { MqttTransport } from '../src/transport/mqtt.js';
import { parseConf, runSession } from './remote-update-lib.mjs';

const HOUR = 3600 * 1000;
const COMMAND_VALID_MS = 3 * HOUR;
const RETRY_MS = { weak: 3 * HOUR, failed: HOUR };
const RELEASES = 'https://github.com/skwarq/GrainMeter/releases/download';

const { values: args } = parseArgs({
  options: {
    version: { type: 'string' },
    set: { type: 'string', multiple: true, default: [] },
    'min-rssi': { type: 'string', default: '-88' },
    config: { type: 'string', default: new URL('../../config/device.conf', import.meta.url).pathname },
    check: { type: 'boolean', default: false },
    once: { type: 'boolean', default: false },
    via: { type: 'string', default: 'both' },
  },
});
const minRssi = Number(args['min-rssi']);
if (
  (!args.check && !/^\d+\.\d+\.\d+$/.test(args.version ?? '')) ||
  !Number.isInteger(minRssi) ||
  !['both', 'download', 'chunks'].includes(args.via)
) {
  console.error('usage: remote-update.mjs --version X.Y.Z [--set key=value]... [--min-rssi=-88] | --check');
  process.exit(2);
}
const conf = parseConf(readFileSync(args.config, 'utf8'));
const missing = ['web_url', 'web_user', 'web_pass', 'remote_id', 'svc_pass', 'talkback_id', 'talkback_key'].filter(
  (k) => !conf[k],
);
if (missing.length) {
  console.error('missing in the configuration: ' + missing.join(', '));
  process.exit(2);
}
const settings = Object.fromEntries(new URLSearchParams(args.set.join('&')));
const log = (...a) => console.log(new Date().toLocaleString('sv-SE'), ...a);
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

const talkback = `https://api.thingspeak.com/talkbacks/${conf.talkback_id}/commands`;
let command = null; // our queued wake command
async function talkbackCall(method, url, fields = {}) {
  const r = await fetch(url, {
    method,
    body: new URLSearchParams({ api_key: conf.talkback_key, ...fields }),
    signal: AbortSignal.timeout(15000),
  });
  if (!r.ok && r.status !== 404) throw new Error('TalkBack HTTP ' + r.status);
  return r;
}
async function withdraw() {
  if (!command) return;
  await talkbackCall('DELETE', `${talkback}/${command.id}.json`);
  command = null;
}
async function queueWake() {
  await withdraw(); // an expired command would use up one wake-up
  const until = Date.now() + COMMAND_VALID_MS;
  const r = await talkbackCall('POST', talkback + '.json', {
    command_string: `REMOTE 30 ${Math.floor(until / 1000)}`,
  });
  const { id } = await r.json();
  if (!id) throw new Error('TalkBack did not accept the command');
  command = { id, until };
  log('wake command queued');
}
async function image() {
  const name = `grainmeter-${args.version}-esp32c6-ota.bin`;
  const get = async (file) => {
    const r = await fetch(`${RELEASES}/v${args.version}/${file}`, { signal: AbortSignal.timeout(120000) });
    if (!r.ok) throw new Error(`${file}: HTTP ${r.status}`);
    return r;
  };
  const manifest = await (await get('manifest.json')).json();
  const bytes = await (await get(name)).arrayBuffer();
  const sha = Buffer.from(await crypto.subtle.digest('SHA-256', bytes)).toString('hex');
  if (manifest.version !== args.version || manifest.sha256 !== sha)
    throw new Error('image does not match its manifest');
  return new File([bytes], name);
}

const transport = new MqttTransport({
  url: conf.web_url,
  username: conf.web_user,
  password: conf.web_pass,
  id: conf.remote_id,
  servicePassword: conf.svc_pass,
});
const request = (method, path, options) => transport.request(method, path, options);
const online = () => transport.status.state === 'online' && transport.status.verified;

process.on('SIGINT', stop);
process.on('SIGTERM', stop);
async function stop() {
  await withdraw().catch((e) => log('wake command not withdrawn:', e.message));
  process.exit(130);
}

const file = args.check || args.via === 'download' ? undefined : await image();
if (file) log(`image ${file.name}: ${file.size} B, checksum OK`);
let connected = false;
let wakeAt = 0;
let sessions = 0;
let done = false;
for (;;) {
  try {
    if (!connected || transport.client.ws?.readyState !== 1) {
      await transport.connect();
      if (!connected) log('connected to the broker, waiting for the device');
      connected = true;
    }
    if (!online()) {
      if (command && Date.now() >= command.until) wakeAt = 0;
      if (Date.now() >= wakeAt) {
        await queueWake();
        wakeAt = command.until;
      }
      await sleep(2000);
      continue;
    }
    command = null; // consumed by this session
    log('session open');
    let result = 'failed';
    try {
      result = args.check
        ? await runSession(request, { version: (await request('GET', '/api/diag')).firmware, log })
        : await runSession(request, {
            version: args.version,
            settings,
            minRssi,
            image: file && (async () => file),
            download: args.via !== 'chunks',
            log,
          });
    } finally {
      sessions++;
      if (online()) await request('POST', '/api/service/exit').catch((e) => log('exit:', e.message));
      wakeAt = Date.now() + (RETRY_MS[result] ?? 0);
    }
    if (result === 'done') {
      log('DONE');
      done = true;
      break;
    }
    if (args.once) break;
    log(`${result}: next try after ${new Date(wakeAt).toLocaleTimeString('sv-SE')}`);
    await sleep(5000);
  } catch (e) {
    log('error:', e.message);
    if (args.once && sessions) break;
    await sleep(30000);
  }
}
transport.close();
process.exit(done ? 0 : 1);
