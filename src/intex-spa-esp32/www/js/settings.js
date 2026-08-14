const API = '/api';

async function loadMqtt() {
  setMsg('mqtt-msg', 'Chargement…', '');
  try {
    const r = await fetch(`${API}/config/mqtt`);
    if (!r.ok) throw new Error(`HTTP ${r.status}`);
    const c = await r.json();
    document.getElementById('m-server').value = c.server || '';
    document.getElementById('m-port').value   = c.port || 1883;
    document.getElementById('m-user').value   = c.user || '';
    document.getElementById('m-client').value = c.clientId || '';
    document.getElementById('m-pass-hint').textContent =
      c.passwordSet ? '(défini — laisser vide pour conserver)' : '(non défini)';
    setMsg('mqtt-msg', '', '');
  } catch (e) {
    setMsg('mqtt-msg', 'Erreur de chargement', 'text-danger');
  }
}

async function saveMqtt(ev) {
  ev.preventDefault();
  const body = {
    server:   document.getElementById('m-server').value.trim(),
    port:     parseInt(document.getElementById('m-port').value, 10),
    user:     document.getElementById('m-user').value,
    password: document.getElementById('m-pass').value,
    clientId: document.getElementById('m-client').value.trim()
  };
  if (!body.server) {
    setMsg('mqtt-msg', 'Serveur requis', 'text-danger');
    return;
  }
  setMsg('mqtt-msg', 'Enregistrement…', '');
  try {
    const r = await fetch(`${API}/config/mqtt`, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(body)
    });
    if (!r.ok) {
      const err = await r.json().catch(() => ({}));
      throw new Error(err.error || `HTTP ${r.status}`);
    }
    document.getElementById('m-pass').value = '';
    setMsg('mqtt-msg', 'Enregistré — reconnexion MQTT en cours', 'text-success');
    setTimeout(loadMqtt, 800);
  } catch (e) {
    setMsg('mqtt-msg', `Erreur : ${e.message}`, 'text-danger');
  }
}

async function resetWifi() {
  if (!confirm('Oublier le WiFi et redémarrer ?')) return;
  setMsg('wifi-msg', 'Redémarrage…', '');
  try {
    await fetch(`${API}/wifi/reset`, { method: 'POST' });
    setMsg('wifi-msg',
      'L\'ESP32 redémarre. Connectez-vous au WiFi "intex-spa-setup" pour reconfigurer.',
      'text-warning');
  } catch (e) {
    setMsg('wifi-msg', 'Erreur', 'text-danger');
  }
}

function setMsg(id, txt, cls) {
  const el = document.getElementById(id);
  el.textContent = txt;
  el.className = `small mt-2 ${cls}`;
}

document.getElementById('mqtt-form').addEventListener('submit', saveMqtt);
document.getElementById('mqtt-reload').addEventListener('click', loadMqtt);
document.getElementById('wifi-reset').addEventListener('click', resetWifi);

loadMqtt();
