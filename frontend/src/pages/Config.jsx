import { useEffect, useState } from 'preact/hooks';
import * as api from '../api.js';
import { useI18n, errorText } from '../components/i18n.js';
import { useAction, useLoad, useStatus } from '../components/hooks.js';
import { Card, Button, Result, Loading, PageHead, Badge } from '../components/ui.jsx';
import { describeError } from '../lib/errors.js';
import { formatDuration, samplesPerUpload } from '../lib/format.js';
import { validateNetworkAndPower } from '../lib/power.js';
import { WifiPicker } from '../components/WifiPicker.jsx';

const TEXT_FIELDS = [
  'alarm_temp_c',
  'alarm_rise_c',
  'alarm_rise_h',
  'alarm_repeat_min',
  'alarm_silent_h',
  'notify_ntfy_url',
  'notify_tg_chat',
  'name',
  'wifi_ssid',
  'report_url',
  'ts_channel',
  'diag_channel',
  'measure_s',
  'upload_s',
  'diag_every_h',
  'batt_low_mv',
  'batt_crit_mv',
  'batt_capacity_mah',
  'update_url',
  'update_check_h',
  'static_ip',
  'gateway',
  'netmask',
  'dns',
  'log_level',
  'log_dest',
  'log_host',
  'log_port',
  'ap_delay_s',
  'remote_url',
  'remote_user',
  'remote_id',
  'talkback_id',
  'remote_budget_min',
  'remote_idle_min',
];
const SECRET_FIELDS = ['wifi_pass', 'ts_key', 'diag_key', 'notify_tg_token', 'remote_pass', 'talkback_key'];

function fromConfig(c) {
  const f = {};
  for (const k of TEXT_FIELDS) f[k] = c[k] === undefined || c[k] === null ? '' : String(c[k]);
  for (const k of SECRET_FIELDS) f[k] = '';
  f.wifi_pass_clear = false;
  f.log_udp = !!c.log_udp;
  f.log_dest = c.log_dest || 'udp';
  f.svc_pass = '';
  f.svc_pass2 = '';
  return f;
}

function Field({ label, hint, children, wide }) {
  return (
    <label class={'field' + (wide ? ' field-wide' : '')}>
      <span>{label}</span>
      {children}
      {hint && <small class="hint">{hint}</small>}
    </label>
  );
}

export function Config() {
  const { t } = useI18n();
  const { refresh } = useStatus();
  const cfg = useLoad(() => api.getConfig());
  const act = useAction();
  const notify = useAction();
  const [f, setF] = useState(null);
  const [localErr, setLocalErr] = useState('');

  useEffect(() => {
    if (cfg.data) setF(fromConfig(cfg.data));
  }, [cfg.data]);

  if (cfg.error && !cfg.data) return <p class="result result-error">{errorText(t, describeError(cfg.error))}</p>;
  if (!f || !cfg.data) return <Loading text={t('common.loading')} />;
  const c = cfg.data;

  const set = (k) => (e) => {
    const el = e.currentTarget;
    setF({ ...f, [k]: el.type === 'checkbox' ? el.checked : el.value });
  };
  const secret = (k, isSet) => ({
    type: 'password',
    autocomplete: 'new-password',
    value: f[k],
    onInput: set(k),
    placeholder: isSet ? t('config.secretSet') : t('config.secretUnset'),
  });

  const spu = samplesPerUpload(f.measure_s, f.upload_s);

  const pickNetwork = (ssid, secure) => {
    setF({ ...f, wifi_ssid: ssid, wifi_pass: '', wifi_pass_clear: !secure });
    setLocalErr('');
    if (secure) setTimeout(() => document.getElementById('wifi-pass')?.focus(), 0);
  };

  // Body for "Connect and save" (Wi-Fi + IP fields only), or an error text
  // shown next to the picker.
  const joinForm = () => {
    const ssid = f.wifi_ssid.trim();
    if (ssid !== c.wifi_ssid && !f.wifi_pass && !f.wifi_pass_clear) return t('wifi.needPass');
    const netErr = validateNetworkAndPower(f);
    if (netErr) return t(netErr);
    const form = { wifi_ssid: ssid };
    for (const k of ['static_ip', 'gateway', 'netmask', 'dns']) form[k] = f[k].trim();
    if (f.wifi_pass_clear) form.wifi_pass_clear = 1;
    else if (f.wifi_pass) form.wifi_pass = f.wifi_pass;
    return form;
  };

  const submit = (e) => {
    e.preventDefault();
    setLocalErr('');
    if (f.svc_pass && f.svc_pass !== f.svc_pass2) {
      setLocalErr(t('config.svcMismatch'));
      act.setResult(null);
      return;
    }
    const netErr = validateNetworkAndPower(f);
    if (netErr) {
      setLocalErr(t(netErr));
      act.setResult(null);
      return;
    }
    const form = {};
    for (const k of TEXT_FIELDS) form[k] = f[k].trim();
    for (const k of SECRET_FIELDS) if (f[k]) form[k] = f[k];
    if (f.wifi_pass_clear) {
      form.wifi_pass_clear = 1;
      delete form.wifi_pass;
    }
    if (f.svc_pass) form.svc_pass = f.svc_pass;
    form.log_udp = f.log_udp ? 1 : 0;
    act
      .run(() => api.saveConfig(form), { ok: (r) => r.message || t('config.saved') })
      .then((r) => {
        if (r) {
          cfg.reload();
          refresh();
        }
      });
  };

  return (
    <form onSubmit={submit} autocomplete="off">
      <PageHead title={t('nav.config')} sub={t('config.sub')} />

      <Card title={t('config.device')} icon="chip">
        <div class="form-grid">
          <Field label={t('config.name')}>
            <input type="text" maxLength={31} value={f.name} onInput={set('name')} />
          </Field>
        </div>
      </Card>

      <Card title="Wi-Fi" icon="wifi">
        <div class="form-grid">
          <Field label={t('config.ssid')}>
            <input
              type="text"
              maxLength={32}
              value={f.wifi_ssid}
              onInput={set('wifi_ssid')}
              autocapitalize="off"
              spellcheck={false}
            />
          </Field>
          <Field label={t('config.wifiPass')} hint={t('config.secretHint')}>
            <input id="wifi-pass" {...secret('wifi_pass', c.wifi_pass_set)} disabled={f.wifi_pass_clear} />
          </Field>
          <label class="check field-wide">
            <input type="checkbox" checked={f.wifi_pass_clear} onChange={set('wifi_pass_clear')} />
            <span>{t('config.wifiOpen')}</span>
          </label>
          <p class="muted small field-wide">{t('config.staticHint')}</p>
          <Field label={t('config.staticIp')}>
            <input
              type="text"
              inputMode="decimal"
              maxLength={15}
              placeholder="a.b.c.d"
              value={f.static_ip}
              onInput={set('static_ip')}
              autocapitalize="off"
              spellcheck={false}
            />
          </Field>
          <Field label={t('config.gateway')}>
            <input
              type="text"
              inputMode="decimal"
              maxLength={15}
              placeholder="a.b.c.d"
              value={f.gateway}
              onInput={set('gateway')}
              autocapitalize="off"
              spellcheck={false}
            />
          </Field>
          <Field label={t('config.netmask')}>
            <input
              type="text"
              inputMode="decimal"
              maxLength={15}
              placeholder="a.b.c.d"
              value={f.netmask}
              onInput={set('netmask')}
              autocapitalize="off"
              spellcheck={false}
            />
          </Field>
          <Field label={t('config.dns')}>
            <input
              type="text"
              inputMode="decimal"
              maxLength={15}
              placeholder="a.b.c.d"
              value={f.dns}
              onInput={set('dns')}
              autocapitalize="off"
              spellcheck={false}
            />
          </Field>
          <WifiPicker
            form={f}
            onPick={pickNetwork}
            joinForm={joinForm}
            onJoined={() => {
              cfg.reload();
              refresh();
            }}
          />
        </div>
      </Card>

      <Card title={t('config.remoteAccess')} icon="wifi">
        <div class="form-grid">
          {['remote_url', 'remote_user', 'remote_id', 'talkback_id', 'remote_budget_min', 'remote_idle_min'].map(
            (k) => (
              <Field key={k} label={t('config.' + k)}>
                <input
                  value={f[k]}
                  onInput={set(k)}
                  type={k === 'talkback_id' || (k.startsWith('remote_') && k.endsWith('_min')) ? 'number' : 'text'}
                  min={k === 'remote_idle_min' ? 1 : 0}
                  max={k === 'remote_idle_min' ? 60 : k === 'remote_budget_min' ? 1440 : 4294967295}
                  maxLength={{ remote_url: 96, remote_user: 64, remote_id: 24 }[k]}
                />
              </Field>
            ),
          )}
          {['remote_pass', 'talkback_key'].map((k) => (
            <Field key={k} label={t('config.' + k)} hint={t('config.secretHint')}>
              <input {...secret(k, c[k + '_set'])} maxLength={k === 'talkback_key' ? 32 : 64} />
            </Field>
          ))}
        </div>
        <p class="hint">{t('config.talkbackHint')}</p>
      </Card>

      <Card title="ThingSpeak" icon="upload">
        <div class="form-grid">
          <Field label={t('config.reportUrl')} hint={t('config.reportUrlHint')} wide>
            <input
              type="url"
              value={f.report_url}
              onInput={set('report_url')}
              autocapitalize="off"
              spellcheck={false}
            />
          </Field>
          <Field label={t('config.channel')}>
            <input type="number" inputMode="numeric" min="0" value={f.ts_channel} onInput={set('ts_channel')} />
          </Field>
          <Field label={t('config.writeKey')} hint={t('config.keyHint')}>
            <input {...secret('ts_key', c.ts_key_set)} autocapitalize="characters" />
          </Field>
          <Field label={t('config.diagChannel')} hint={t('config.diagHint')}>
            <input type="number" inputMode="numeric" min="0" value={f.diag_channel} onInput={set('diag_channel')} />
          </Field>
          <Field label={t('config.diagKey')} hint={t('config.keyHint')}>
            <input {...secret('diag_key', c.diag_key_set)} autocapitalize="characters" />
          </Field>
          <Field label={t('config.diagEvery')} hint={t('config.diagEveryHint')}>
            <input
              type="number"
              inputMode="numeric"
              min="0"
              max="168"
              value={f.diag_every_h}
              onInput={set('diag_every_h')}
            />
          </Field>
        </div>
      </Card>

      <Card title={t('config.power')} icon="battery">
        <div class="form-grid">
          <Field label={t('config.battLow')} hint={t('config.battLowHint')}>
            <input
              type="number"
              inputMode="numeric"
              min="0"
              max="4500"
              value={f.batt_low_mv}
              onInput={set('batt_low_mv')}
            />
          </Field>
          <Field label={t('config.battCrit')} hint={t('config.battCritHint')}>
            <input
              type="number"
              inputMode="numeric"
              min="0"
              max="4500"
              value={f.batt_crit_mv}
              onInput={set('batt_crit_mv')}
            />
          </Field>
          <Field label={t('config.battCapacity')}>
            <input
              type="number"
              inputMode="numeric"
              min="100"
              max="20000"
              step="1"
              required
              value={f.batt_capacity_mah}
              onInput={set('batt_capacity_mah')}
            />
          </Field>
        </div>
      </Card>

      <Card title={t('config.remote')} icon="update">
        <div class="form-grid">
          <Field label={t('config.updateUrl')} hint={t('config.updateUrlHint')} wide>
            <input
              type="url"
              value={f.update_url}
              onInput={set('update_url')}
              placeholder="https://…/manifest.json"
              autocapitalize="off"
              spellcheck={false}
            />
          </Field>
          <Field label={t('config.updateCheck')} hint={t('config.updateCheckHint')}>
            <input
              type="number"
              inputMode="numeric"
              min="0"
              max="720"
              value={f.update_check_h}
              onInput={set('update_check_h')}
            />
          </Field>
        </div>
      </Card>

      <Card title={t('config.schedule')} icon="clock">
        <div class="form-grid">
          <Field label={t('config.measureS')} hint={formatDuration(Number(f.measure_s))}>
            <input type="number" inputMode="numeric" min="1" value={f.measure_s} onInput={set('measure_s')} />
          </Field>
          <Field label={t('config.uploadS')} hint={formatDuration(Number(f.upload_s))}>
            <input type="number" inputMode="numeric" min="15" value={f.upload_s} onInput={set('upload_s')} />
          </Field>
        </div>
        <p class="callout">
          {spu === null ? (
            t('config.spuInvalid')
          ) : (
            <>
              {t('config.spu')} <b>{spu}</b>
              {Number(f.upload_s) < Number(f.measure_s) && (
                <>
                  {' '}
                  <Badge tone="warn">{t('config.uploadLtMeasure')}</Badge>
                </>
              )}
            </>
          )}
        </p>
      </Card>

      <Card title={t('alarm.title')} icon="warn">
        <div class="form-grid">
          {['alarm_temp_c', 'alarm_rise_c', 'alarm_rise_h', 'alarm_repeat_min', 'alarm_silent_h'].map((k) => (
            <Field key={k} label={t('alarm.' + k)}>
              <input
                type="number"
                step={k.endsWith('_c') ? '0.01' : '1'}
                min={k === 'alarm_rise_h' ? '1' : '0'}
                max={
                  { alarm_temp_c: 80, alarm_rise_c: 20, alarm_rise_h: 72, alarm_repeat_min: 1440, alarm_silent_h: 72 }[
                    k
                  ]
                }
                value={f[k]}
                onInput={set(k)}
              />
            </Field>
          ))}
        </div>
        <p class="hint">{t('alarm.hint')}</p>
      </Card>
      <Card title={t('alarm.notify')} icon="upload">
        <div class="form-grid">
          <Field label="ntfy URL" hint={t('alarm.ntfyHint')}>
            <input
              value={f.notify_ntfy_url}
              onInput={set('notify_ntfy_url')}
              maxLength={159}
              placeholder="https://ntfy.sh/moj-silos"
            />
          </Field>
          <Field label={t('alarm.token')}>
            <input {...secret('notify_tg_token', c.notify_tg_token_set)} maxLength={95} />
          </Field>
          <Field label={t('alarm.chat')}>
            <input value={f.notify_tg_chat} onInput={set('notify_tg_chat')} maxLength={63} />
          </Field>
        </div>
        <p class="hint">{t('alarm.testHint')}</p>
        <Button
          busy={notify.busy}
          onClick={() =>
            notify.run(() => api.notifyTest(), {
              ok: (r) =>
                ['ntfy', 'telegram']
                  .map(
                    (k) =>
                      k + ': ' + (!r[k].enabled ? t('alarm.disabled') : r[k].ok ? t('common.ok') : t('common.failed')),
                  )
                  .join(' · '),
            })
          }
        >
          {t('alarm.test')}
        </Button>
        <Result result={notify.result} />
      </Card>

      <Card title={t('config.logs')} icon="diag">
        <div class="form-grid">
          <Field label={t('config.logMode')}>
            <select
              value={f.log_udp ? f.log_dest : 'portal'}
              onChange={(e) => {
                const mode = e.currentTarget.value;
                setF((x) => ({ ...x, log_udp: mode !== 'portal', log_dest: mode === 'portal' ? x.log_dest : mode }));
              }}
            >
              <option value="portal">{t('config.logModePortal')}</option>
              <option value="udp">UDP</option>
              <option value="mqtt">MQTT</option>
            </select>
          </Field>
          <Field label={t('config.logLevel')}>
            <select value={f.log_level} onChange={set('log_level')}>
              <option value="1">{t('config.logLevel1')}</option>
              <option value="2">{t('config.logLevel2')}</option>
              <option value="3">{t('config.logLevel3')}</option>
              <option value="4">{t('config.logLevel4')}</option>
            </select>
          </Field>
          <Field label={t('config.logHost')} hint={t('config.logHostHint')}>
            <input
              type="text"
              inputMode="decimal"
              maxLength={15}
              placeholder="255.255.255.255"
              value={f.log_host}
              onInput={set('log_host')}
              disabled={!f.log_udp || f.log_dest !== 'udp'}
              autocapitalize="off"
              spellcheck={false}
            />
          </Field>
          <Field label={t('config.logPort')}>
            <input
              type="number"
              inputMode="numeric"
              min="1"
              max="65535"
              value={f.log_port}
              onInput={set('log_port')}
              disabled={!f.log_udp || f.log_dest !== 'udp'}
            />
          </Field>
          <p class="muted small field-wide">
            {!f.log_udp ? (
              t('config.logPortalHint')
            ) : f.log_dest === 'mqtt' ? (
              t('config.logMqttHint')
            ) : (
              <>
                {t('config.logHint')} <code>nc -ulk {f.log_port || 5514}</code>
              </>
            )}
          </p>
        </div>
      </Card>

      <Card title={t('config.service')} icon="lock">
        <div class="form-grid">
          <Field label={t('config.apDelay')} hint={t('config.apDelayHint')}>
            <input
              type="number"
              inputMode="numeric"
              min="0"
              max="3600"
              value={f.ap_delay_s}
              onInput={set('ap_delay_s')}
            />
          </Field>
          {c.ap_enabled === false && <p class="callout field-wide">{t('config.apDisabled')}</p>}
          <Field label={t('config.svcPass')} hint={t('config.svcHint')}>
            <input
              type="password"
              autocomplete="new-password"
              value={f.svc_pass}
              onInput={set('svc_pass')}
              placeholder={c.svc_pass_set ? t('config.secretSet') : t('config.secretUnset')}
            />
          </Field>
          <Field label={t('config.svcPass2')}>
            <input type="password" autocomplete="new-password" value={f.svc_pass2} onInput={set('svc_pass2')} />
          </Field>
        </div>
      </Card>

      <div class="savebar">
        {localErr && (
          <p class="result result-error" role="alert">
            {localErr}
          </p>
        )}
        <Result result={act.result} />
        <div class="savebar-actions">
          <Button onClick={() => setF(fromConfig(c))} disabled={act.busy}>
            {t('config.reset')}
          </Button>
          <Button type="submit" variant="primary" busy={act.busy}>
            {t('common.save')}
          </Button>
        </div>
      </div>
    </form>
  );
}
