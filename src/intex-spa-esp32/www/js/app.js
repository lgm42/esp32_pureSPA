// ── Intex Spa — Front-end minimaliste ─────────────────────────────────────────

const API = '/api';
let _state = {};
let _tempSet = 20;

// ── Polling état ──────────────────────────────────────────────────────────────
async function fetchState() {
  try {
    const r = await fetch(`${API}/state`);
    if (!r.ok) throw new Error(`HTTP ${r.status}`);
    const s = await r.json();
    applyState(s);
    setStatus('Connecté', 'text-success');
  } catch (e) {
    setStatus('Hors ligne', 'text-danger');
  }
}

// ── Appliquer l'état dans l'UI ─────────────────────────────────────────────────
function applyState(s) {
  _state = s;

  // Température
  document.getElementById('temp-actual').textContent =
    s.valid ? `${s.tempActual}°` : '--°';
  _tempSet = (s.tempSet > 0) ? s.tempSet : _tempSet;
  document.getElementById('temp-set').textContent = _tempSet;

  // Boutons ON/OFF
  toggleBtn('btn-power',  s.power);
  toggleBtn('btn-filter', s.filter);
  toggleBtn('btn-bubble', s.bubble);
  toggleBtn('btn-heater', s.heater);

  // Badge chauffe atteinte
  const hr = document.getElementById('heat-reached');
  if (s.heatReached) hr.classList.remove('d-none');
  else               hr.classList.add('d-none');

  // Erreur spa
  const errEl = document.getElementById('spa-error');
  if (s.error && s.error.length > 0) {
    errEl.textContent = `Erreur spa : ${s.error}`;
    errEl.classList.remove('d-none');
  } else {
    errEl.classList.add('d-none');
  }
}

function toggleBtn(id, active) {
  const el = document.getElementById(id);
  if (!el) return;
  if (active) el.classList.add('active');
  else        el.classList.remove('active');
}

function setStatus(msg, cls) {
  const el = document.getElementById('conn-status');
  el.textContent = msg;
  el.className = `small ${cls}`;
}

// ── Commande API ───────────────────────────────────────────────────────────────
async function sendCmd(cmd, value) {
  try {
    await fetch(`${API}/command`, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ cmd, value })
    });
    // Refresh rapide après commande
    setTimeout(fetchState, 500);
  } catch (e) {
    console.error('cmd error', e);
  }
}

// ── Boutons ON/OFF ─────────────────────────────────────────────────────────────
document.querySelectorAll('.spa-btn').forEach(btn => {
  btn.addEventListener('click', () => {
    const cmd = btn.dataset.cmd;
    const isOn = !btn.classList.contains('active');
    sendCmd(cmd, isOn ? 'on' : 'off');
  });
});

// ── Température consigne ───────────────────────────────────────────────────────
document.getElementById('btn-temp-up').addEventListener('click', () => {
  if (_tempSet < 40) {
    _tempSet++;
    document.getElementById('temp-set').textContent = _tempSet;
    sendCmd('temp', String(_tempSet));
  }
});

document.getElementById('btn-temp-down').addEventListener('click', () => {
  if (_tempSet > 20) {
    _tempSet--;
    document.getElementById('temp-set').textContent = _tempSet;
    sendCmd('temp', String(_tempSet));
  }
});

// ── Init ───────────────────────────────────────────────────────────────────────
fetchState();
setInterval(fetchState, 3000);
