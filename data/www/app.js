// Minimal spa control client. Speaks the /ws JSON protocol defined in
// web_ui.cpp: receives {type:"status", ...} frames and sends
// {action:"...", value:...} commands.

(() => {
  const conn_badge   = document.getElementById("conn");
  const water_temp   = document.getElementById("water_temp");
  const target_temp  = document.getElementById("target_temp");
  const heating_span = document.getElementById("heating");
  const error_span   = document.getElementById("error");

  const switches = {
    sw_power:  "set_power",
    sw_filter: "set_filter",
    sw_heater: "set_heater",
    sw_bubble: "set_bubble",
  };

  let socket = null;
  let suppress_echo = false;

  function connect() {
    const url = `ws://${location.host}/ws`;
    socket = new WebSocket(url);

    socket.onopen = () => {
      conn_badge.textContent = "online";
      conn_badge.classList.remove("offline");
      conn_badge.classList.add("online");
    };
    socket.onclose = () => {
      conn_badge.textContent = "offline";
      conn_badge.classList.remove("online");
      conn_badge.classList.add("offline");
      setTimeout(connect, 2000);
    };
    socket.onerror = () => socket.close();
    socket.onmessage = (ev) => {
      try {
        const msg = JSON.parse(ev.data);
        if (msg.type === "status") render_status(msg);
      } catch (_) { /* ignore malformed */ }
    };
  }

  function render_status(s) {
    water_temp.textContent  = s.fresh ? s.water_temp_c : "--";
    target_temp.textContent = (s.fresh && s.target_temp_c !== undefined)
      ? s.target_temp_c : "--";
    heating_span.textContent = s.heating_active ? "yes" : "no";
    error_span.textContent   = s.error_code ? s.error_code : "none";

    suppress_echo = true;
    document.getElementById("sw_power").checked  = !!s.power;
    document.getElementById("sw_filter").checked = !!s.filter;
    document.getElementById("sw_heater").checked = !!s.heater;
    document.getElementById("sw_bubble").checked = !!s.bubble;
    suppress_echo = false;
  }

  function send(action, value) {
    if (!socket || socket.readyState !== WebSocket.OPEN) return;
    socket.send(JSON.stringify({ action, value }));
  }

  for (const [id, action] of Object.entries(switches)) {
    document.getElementById(id).addEventListener("change", (ev) => {
      if (suppress_echo) return;
      send(action, ev.target.checked);
    });
  }
  for (const btn of document.querySelectorAll(".temp-buttons button")) {
    btn.addEventListener("click", () => send(btn.dataset.action, null));
  }

  connect();
})();
