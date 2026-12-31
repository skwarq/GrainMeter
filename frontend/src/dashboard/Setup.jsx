import { useState } from 'preact/hooks';
import { useI18n } from '../components/i18n.js';
import { Card, Button, Logo } from '../components/ui.jsx';
import { DEFAULTS, validateSettings } from './settings.js';
import { loadRemote, saveRemote } from '../lib/remote-store.js';

const REMOTE_INPUTS = [
  ['url', 'text'],
  ['username', 'text'],
  ['password', 'password'],
  ['id', 'text'],
  ['servicePassword', 'password'],
  ['talkbackId', 'text'],
  ['talkbackKey', 'password'],
];

function Field({ label, hint, children }) {
  return (
    <label class="field">
      <span>{label}</span>
      {children}
      {hint && <small class="hint">{hint}</small>}
    </label>
  );
}

/** First run and settings: channel IDs, read keys and alert thresholds. */
export function Setup({ initial, onSave, onCancel, onForget }) {
  const { t } = useI18n();
  const [f, setF] = useState({ ...DEFAULTS, ...(initial || {}) });
  const [err, setErr] = useState('');
  const set = (k) => (e) => setF({ ...f, [k]: e.currentTarget.value });
  // Remote access: the same stored entry as remote.html (one place to type).
  const [remote] = useState(loadRemote);
  const [r, setR] = useState(remote.form);
  const [rememberSecrets, setRememberSecrets] = useState(remote.remembered);

  const submit = (e) => {
    e.preventDefault();
    const clean = {
      ...f,
      channelId: String(f.channelId).trim(),
      readKey: f.readKey.trim(),
      diagChannelId: String(f.diagChannelId).trim(),
      diagReadKey: f.diagReadKey.trim(),
    };
    const v = validateSettings(clean);
    if (v) return setErr(t(v));
    try {
      saveRemote(r, rememberSecrets);
    } catch {
      /* storage blocked: the dashboard settings below still apply */
    }
    onSave({
      ...clean,
      maxTemp: clean.maxTemp === '' ? null : Number(clean.maxTemp),
      risePerDay: clean.risePerDay === '' ? 0 : Number(clean.risePerDay),
      staleMinutes: clean.staleMinutes === '' ? 0 : Number(clean.staleMinutes),
      diameterM: Number(clean.diameterM) || 0,
      density: Number(clean.density) || 0,
    });
  };

  const key = (k) => ({
    type: 'password',
    autocomplete: 'off',
    autocapitalize: 'characters',
    spellcheck: false,
    value: f[k],
    onInput: set(k),
  });

  return (
    <form class="dash-setup" onSubmit={submit} autocomplete="off">
      <div class="dash-setup-head">
        <Logo size={40} />
        <div>
          <h1>{t('dash.title')}</h1>
          <p class="muted">{t('dash.setupSub')}</p>
        </div>
      </div>

      <Card title={t('dash.mainChannel')} icon="sensors">
        <div class="form-grid">
          <Field label="Channel ID" hint={t('dash.channelHint')}>
            <input type="text" inputMode="numeric" value={f.channelId} onInput={set('channelId')} required />
          </Field>
          <Field label="Read API Key" hint={t('dash.readKeyHint')}>
            <input {...key('readKey')} />
          </Field>
        </div>
      </Card>

      <Card title={t('dash.diagChannel')} icon="diag">
        <div class="form-grid">
          <Field label="Channel ID" hint={t('dash.optional')}>
            <input type="text" inputMode="numeric" value={f.diagChannelId} onInput={set('diagChannelId')} />
          </Field>
          <Field label="Read API Key" hint={t('dash.optional')}>
            <input {...key('diagReadKey')} />
          </Field>
        </div>
      </Card>

      <Card title={t('dash.remoteCard')} icon="wifi">
        <p class="muted small">{t('dash.remoteHint')}</p>
        <div class="form-grid">
          {REMOTE_INPUTS.map(([k, type]) => (
            <Field key={k} label={t('connection.' + k)}>
              <input
                type={type}
                autocomplete="off"
                autocapitalize="off"
                spellcheck={false}
                value={r[k] || ''}
                onInput={(e) => setR({ ...r, [k]: e.currentTarget.value })}
              />
            </Field>
          ))}
          <label class="check field-wide">
            <input
              type="checkbox"
              checked={rememberSecrets}
              onChange={(e) => setRememberSecrets(e.currentTarget.checked)}
            />
            <span>{t('dash.rememberSecrets')}</span>
          </label>
        </div>
      </Card>

      <Card title={t('dash.alertsTitle')} icon="warn">
        <div class="form-grid">
          <Field label={t('dash.maxTemp')} hint={t('dash.maxTempHint')}>
            <input type="number" step="0.5" value={f.maxTemp ?? ''} onInput={set('maxTemp')} />
          </Field>
          <Field label={t('dash.risePerDay')} hint={t('dash.risePerDayHint')}>
            <input type="number" step="0.5" min="0" value={f.risePerDay} onInput={set('risePerDay')} />
          </Field>
          <Field label={t('dash.staleMinutes')} hint={t('dash.staleHint')}>
            <input type="number" step="10" min="0" value={f.staleMinutes} onInput={set('staleMinutes')} />
          </Field>
        </div>
      </Card>

      <Card title={t('dash.siloSize')} icon="overview">
        <div class="form-grid">
          <Field label={t('dash.diameter')} hint={t('dash.diameterHint')}>
            <input type="number" step="0.01" min="0" value={f.diameterM || ''} onInput={set('diameterM')} />
          </Field>
          <Field label={t('dash.density')} hint={t('dash.densityHint')}>
            <input type="number" step="0.01" min="0" max="2" value={f.density || ''} onInput={set('density')} />
          </Field>
        </div>
      </Card>

      <p class="callout small">{t('dash.privacy')}</p>
      {err && (
        <p class="result result-error" role="alert">
          {err}
        </p>
      )}
      <div class="dash-setup-actions">
        {onForget && (
          <Button variant="danger-ghost" onClick={onForget}>
            {t('dash.forget')}
          </Button>
        )}
        <span class="spacer" />
        {onCancel && <Button onClick={onCancel}>{t('common.cancel')}</Button>}
        <Button type="submit" variant="primary">
          {t('dash.show')}
        </Button>
      </div>
    </form>
  );
}
