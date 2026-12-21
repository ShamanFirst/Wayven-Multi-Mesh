/* Wayven Multi Mesh: the device's page. No libraries, nothing from the internet but the map's pictures. */
(function () {
  "use strict";

  // ---------------------------------------------------------------- helpers

  var NETS = { mt: "Meshtastic", mc: "MeshCore" };
  var $ = function (id) { return document.getElementById(id); };
  // Elements: h("div.card", {onclick: f, title: "x"}, child, "text", [more]). Text is always text.
  function h(tag, attrs) {
    var p = tag.split("."), e = document.createElement(p[0] || "div");
    if (p.length > 1) e.className = p.slice(1).join(" ");
    var from = 1;
    if (attrs && typeof attrs === "object" && !attrs.nodeType && !Array.isArray(attrs)) {
      from = 2;
      Object.keys(attrs).forEach(function (k) {
        var v = attrs[k];
        if (v == null || v === false) return;
        if (k.slice(0, 2) === "on") e.addEventListener(k.slice(2), v);
        else if (k === "value" || k === "checked" || k === "disabled" || k === "hidden") e[k] = v;
        else e.setAttribute(k, v === true ? "" : v);
      });
    }
    for (var i = from; i < arguments.length; i++) add(e, arguments[i]);
    return e;
  }
  function add(e, c) {
    if (arguments.length > 2) { for (var i = 1; i < arguments.length; i++) add(e, arguments[i]); return; }
    if (c == null || c === false) return;
    if (Array.isArray(c)) c.forEach(function (x) { add(e, x); });
    else e.appendChild(c.nodeType ? c : document.createTextNode(String(c)));
  }
  function icon(name, cls) {
    var ns = "http://www.w3.org/2000/svg", s = document.createElementNS(ns, "svg"), u = document.createElementNS(ns, "use");
    u.setAttribute("href", "#i-" + name);
    if (cls) s.setAttribute("class", cls);
    s.appendChild(u);
    return s;
  }
  function btn(text, ic, f, cls) {
    return h("button.btn" + (cls ? "." + cls : ""), { type: "button", onclick: f }, ic && icon(ic), text && h("span", text));
  }
  function iconBtn(ic, label, f) { return h("button.icon-btn", { type: "button", "aria-label": label, title: label, onclick: f }, icon(ic)); }
  function logo() { return document.importNode($("logo").content, true); }
  function pad(n) { return (n < 10 ? "0" : "") + n; }
  // Texts are written in Polish, which is also their key in the other languages (firmware/web/lang).
  // {0}, {1}… are filled in from the arguments.
  var LANG = window.WMM_LANG || "pl", WORDS = window.WMM_WORDS || {};
  function T(s) {
    var a = arguments, t = WORDS[s] || s;
    return a.length < 2 ? t : t.replace(/\{(\d)\}/g, function (m, i) { var v = a[+i + 1]; return v == null ? "" : v; });
  }
  // plural(3, "węzeł|węzły|węzłów") -> "3 węzły". Polish and Russian have three forms, the others two.
  function plural(n, forms) {
    var f = T(forms).split("|"), d = n % 100, t = n % 10, few = t >= 2 && t <= 4 && (d < 12 || d > 14);
    var one = LANG === "ru" ? t === 1 && d !== 11 : LANG === "fr" ? n < 2 : n === 1;
    return n + " " + (one ? f[0] : f.length < 3 ? f[1] : few ? f[1] : f[2]);
  }
  function num(n) { return String(n).replace(/\B(?=(\d{3})+(?!\d))/g, " "); }
  function fix(n, d) { var t = n.toFixed(d).replace("-", "−"); return LANG === "en" ? t : t.replace(".", ","); }
  function bytes(s) { return new TextEncoder().encode(s).length; }
  function hex8(n) { return ("0000000" + (n >>> 0).toString(16)).slice(-8); }
  function unhex(s) { var a = new Uint8Array(s.length / 2); for (var i = 0; i < a.length; i++) a[i] = parseInt(s.substr(2 * i, 2), 16); return a; }
  function tohex(a) { return Array.prototype.map.call(a, function (b) { return (b < 16 ? "0" : "") + b.toString(16); }).join(""); }
  function now() { return Date.now() / 1000; }
  function hm(t) { var d = new Date(t * 1000); return pad(d.getHours()) + ":" + pad(d.getMinutes()); }
  function clock(t) {
    if (!t) return "";
    var d = new Date(t * 1000);
    return d.toDateString() === new Date().toDateString() ? hm(t) : pad(d.getDate()) + "." + pad(d.getMonth() + 1) + " " + hm(t);
  }
  function full(t) { if (!t) return T("nieznany"); var d = new Date(t * 1000); return pad(d.getDate()) + "." + pad(d.getMonth() + 1) + "." + d.getFullYear() + " " + hm(t) + ":" + pad(d.getSeconds()); }
  function day(t) { var d = new Date(t * 1000); return pad(d.getDate()) + "." + pad(d.getMonth() + 1) + "." + d.getFullYear(); }
  function ago(t) {
    if (!t) return "";
    var s = Math.max(0, now() - t);
    return s < 90 ? T("przed chwilą") : s < 3600 ? T("{0} min temu", Math.floor(s / 60)) : s < 172800 ? T("{0} h temu", Math.floor(s / 3600)) : T("{0} dni temu", Math.floor(s / 86400));
  }
  function span(s) {
    var d = Math.floor(s / 86400), g = Math.floor(s % 86400 / 3600), m = Math.floor(s % 3600 / 60);
    return d ? T("{0} d {1} h", d, g) : g ? g + " h " + m + " min" : m ? m + " min" : Math.floor(s) + " s";
  }
  function metres(a, b) {
    var r = Math.PI / 180, x = Math.sin((b.lat - a.lat) * r / 2), y = Math.sin((b.lon - a.lon) * r / 2);
    return 12742000 * Math.asin(Math.sqrt(x * x + Math.cos(a.lat * r) * Math.cos(b.lat * r) * y * y));
  }
  function bearing(a, b) {
    var r = Math.PI / 180, dl = (b.lon - a.lon) * r;
    var d = Math.atan2(Math.sin(dl) * Math.cos(b.lat * r), Math.cos(a.lat * r) * Math.sin(b.lat * r) - Math.sin(a.lat * r) * Math.cos(b.lat * r) * Math.cos(dl)) / r;
    return ["N", "NE", "E", "SE", "S", "SW", "W", "NW"][Math.round((d + 360) / 45) % 8];
  }
  function dist(m) { return m < 950 ? Math.round(m / 10) * 10 + " m" : m < 99500 ? fix(m / 1000, 1) + " km" : Math.round(m / 1000) + " km"; }
  function size(b) { return b < 1024 ? b + " B" : b < 1048576 ? fix(b / 1024, b < 10240 ? 1 : 0) + " kB" : fix(b / 1048576, 2) + " MB"; }
  function stored(k, v) { try { if (v === undefined) return localStorage.getItem("wmm-" + k); localStorage.setItem("wmm-" + k, v); } catch (e) { /* private window */ } return null; }
  var toastTimer = 0;
  function toast(t) { var e = $("toast"); e.textContent = t; e.hidden = false; clearTimeout(toastTimer); toastTimer = setTimeout(function () { e.hidden = true; }, 2500 + t.length * 45); }
  function copy(text, what) {
    var done = function () { toast((what || T("Skopiowano")) + "."); };
    if (navigator.clipboard && window.isSecureContext) { navigator.clipboard.writeText(text).then(done); return; }
    var a = h("textarea", { style: "position:fixed;opacity:0" });
    a.value = text;
    document.body.appendChild(a);
    a.select();
    var ok = false;
    try { ok = document.execCommand("copy"); } catch (e) { /* shown below */ }
    a.remove();
    if (ok) done(); else sheet(T("Skopiuj ręcznie"), h("textarea.field.mono", { style: "height:160px;padding:12px", value: text }));
  }
  function save(name, text, type) {
    var a = h("a", { href: URL.createObjectURL(new Blob([text], { type: type || "application/json" })), download: name });
    document.body.appendChild(a); a.click(); a.remove();
    setTimeout(function () { URL.revokeObjectURL(a.href); }, 10000);
  }

  // ---------------------------------------------------------------- requests

  var S = { st: null, net: stored("net") === "mc" ? "mc" : "mt", nodes: { mt: null, mc: null }, nodesVer: {}, nodesAt: {}, fails: 0, view: null, boot: 0 };
  function api(path, body) {
    var ctl = new AbortController(), t = setTimeout(function () { ctl.abort(); }, 20000);
    return fetch("/api/" + path, body === undefined ? { signal: ctl.signal, cache: "no-store" }
      : { method: "POST", headers: { "Content-Type": "application/json", "X-Wmm": "1" }, body: JSON.stringify(body), signal: ctl.signal })
      .then(function (r) {
        clearTimeout(t);
        return r.json().then(function (j) {
          if (r.status === 401) { askPin(); }
          if (!r.ok) { var e = new Error(j.error ? T(j.error) : T("Błąd {0}", r.status)); e.status = r.status; throw e; }
          return j;
        });
      }, function () { clearTimeout(t); throw new Error(T("Brak połączenia z urządzeniem")); });
  }
  function q(o) { return Object.keys(o).map(function (k) { return k + "=" + encodeURIComponent(o[k]); }).join("&"); }
  function act(path, body, ok) {
    return api(path, body).then(function (j) { if (ok) toast(ok); poll(true); return j; }, function (e) { if (e.status !== 401) toast(e.message); throw e; });
  }
  function quiet() { /* shown by act() already */ }
  function netOf(id) { return S.st && S.st.nets.filter(function (n) { return n.id === (id || S.net); })[0]; }
  // Meshtastic may be received with two profiles at once. A receiver is one of them, or MeshCore:
  // id mt, mt2 or mc; slot: place of the profile, as the device gives it.
  var SF = { ShortFast: 7, ShortSlow: 8, MediumFast: 9, MediumSlow: 10, LongFast: 11 };
  function profiles() { var n = netOf("mt"); return n && n.profiles || []; }
  function two() { return profiles().length > 1; }
  function receivers() {
    var mt = profiles().map(function (p, i) { return { id: i ? "mt2" : "mt", net: "mt", name: two() ? p.name : NETS.mt, full: NETS.mt + (two() ? " " + p.name : ""), sf: p.sf, sig: p.sig, heard_s: p.heard_s, ok: p.ok }; }), mc = netOf("mc");
    return mt.concat(mc ? [{ id: "mc", net: "mc", name: NETS.mc, full: NETS.mc, sf: mc.sf, sig: mc.sig, heard_s: mc.heard_s, ok: true }] : []);
  }
  function slotOf(name) { return two() && profiles()[1].name === name ? 1 : 0; }
  function prof(name) { return two() && name ? h("small.prof", h("i.key." + (slotOf(name) ? "mt2" : "mt")), name) : null; }
  function rxOfSf(net, sf) { return net === "mc" ? "mc" : two() && profiles()[1].sf === sf ? "mt2" : "mt"; }
  function nameOfSf(sf) { return Object.keys(SF).filter(function (k) { return SF[k] === sf; })[0] || "SF" + sf; }
  // Time on the air in seconds of a packet with len bytes, as the device reckons it.
  function airtime(net, sf, len) {
    var bw = net === "mc" ? 62500 : 250000, pre = net === "mc" ? 32 : 16, cr = net === "mc" ? 4 : 1, bits = sf - (Math.floor(Math.pow(2, sf) * 1000 / bw) >= 16 ? 2 : 0), left = 2 * (len + 2) + 5 - (sf - 2);
    return (pre + 12.25 + (left <= 0 ? 0 : Math.ceil(left / bits) * (4 + cr))) * Math.pow(2, sf) / bw;
  }
  function textAir(net, sf, bytes) { return airtime(net, sf, Math.min(255, bytes + (net === "mc" ? 60 : 40))); }
  function nerd() { var v = stored("nerd"); return v === null ? !!(S.st && S.st.nerd) : v === "1"; }

  // ---------------------------------------------------------------- sheets

  var sheetClosed = null;
  function sheet(title, content, acts, onclose) {
    var box = $("sheet-in");
    box.textContent = "";
    add(box, h("div.sheet-head", h("h2", { id: "sheet-t" }, title), iconBtn("close", T("Zamknij"), closeSheet)));
    add(box, h("div.scroll", content));
    if (acts) add(box, h("div.sheet-actions", acts));
    box.setAttribute("aria-labelledby", "sheet-t");
    sheetClosed = onclose || null;
    $("sheet").hidden = false;
    var f = box.querySelector(".scroll input:not([type=checkbox]), .scroll textarea");
    if (f && window.matchMedia("(hover: hover)").matches) f.focus();
  }
  function closeSheet() { $("sheet").hidden = true; var f = sheetClosed; sheetClosed = null; if (f) f(); }
  $("sheet").addEventListener("click", function (e) { if (e.target === this) closeSheet(); });
  document.addEventListener("keydown", function (e) { if (e.key === "Escape" && !$("sheet").hidden) closeSheet(); });
  function sure(title, text, yes, f, danger) {
    sheet(title, h("p", text), [btn(T("Anuluj"), null, closeSheet), btn(yes, null, function () { closeSheet(); f(); }, danger === false ? "primary" : "danger")]);
  }

  // ---------------------------------------------------------------- nodes

  function loadNodes(net, force) {
    var ver = S.st ? S.st.ver : 0;
    if (S.nodes[net] && !force && (S.nodesVer[net] === ver || Date.now() - (S.nodesAt[net] || 0) < 8000)) return Promise.resolve(S.nodes[net]);
    S.nodesAt[net] = Date.now();
    return api("nodes?net=" + net).then(function (j) {
      S.nodes[net] = j.nodes;
      S.nodesVer[net] = j.ver;
      j.nodes.forEach(function (n) { n.net = net; });
      return j.nodes;
    });
  }
  function nodeBy(net, key) { return (S.nodes[net] || []).filter(function (n) { return n.key === key; })[0]; }
  function nodeName(n) { return n.name || n.id; }
  function hops(n) { return n < 0 ? "" : n === 0 ? T("bezpośrednio") : plural(n, "przeskok|przeskoki|przeskoków"); }
  function battery(n) { return n.bat == null ? "" : n.bat > 100 ? T("zasilanie zewnętrzne") : n.bat + "%"; }
  function away(n) { return S.st && S.st.pos && n.lat != null ? metres(S.st.pos, n) : null; }
  // Meshtastic tells only the last byte of the node a packet came through, MeshCore the first ones.
  function byByte(net, hex) {
    var l = (S.nodes[net] || []).filter(function (n) { return net === "mt" ? n.key.slice(-2) === hex : n.id.slice(0, hex.length) === hex && n.type === 2; });
    return l.length === 1 ? nodeName(l[0]) : l.length ? T("{0} (lub {1})", nodeName(l[0]), plural(l.length - 1, "inny|inne|innych")) : "";
  }

  function facts(rows) {
    var d = h("dl.kv");
    rows.forEach(function (r) { if (r && r[1] !== "" && r[1] != null) add(d, [h("dt", r[0]), h(r[2] ? "dd.mono" : "dd", r[1])]); });
    return d;
  }
  function showNode(net, key) {
    loadNodes(net).then(function () {
      var n = nodeBy(net, key);
      if (!n) { toast(T("Tego węzła nie ma na liście.")); return; }
      drawNode(n);
    }).catch(function (e) { toast(e.message); });
  }
  // Below this SNR the radio cannot read a packet any more, by spreading factor.
  var SNR_MIN = { 7: -7.5, 8: -10, 9: -12.5, 10: -15, 11: -17.5, 12: -20 };
  function snrMin(net, name) { var n = netOf(net); return SNR_MIN[net === "mt" && SF[name] || n && n.sf] || -10; }
  function quality(net, snr, sf) {
    var m = snr - (SNR_MIN[sf] || snrMin(net));
    return { margin: m, word: m >= 15 ? T("bardzo dobry") : m >= 8 ? T("dobry") : m >= 3 ? T("słaby") : T("na granicy odbioru"), level: m >= 8 ? "ok" : m >= 3 ? "warn" : "bad" };
  }
  var ROLES = { 0: T("Zwykły węzeł: pisze i przekazuje wiadomości innych."), 1: T("Pisze, ale nie przekazuje cudzych wiadomości."), 2: T("Stoi w dobrym miejscu i przekazuje wiadomości jako pierwszy."), 3: T("Przekazuje jak router, a przy tym służy do pisania."), 4: T("Tylko przekazuje, nie pokazuje się na listach."), 5: T("Wysyła głównie swoje położenie."), 6: T("Wysyła głównie pomiary."), 8: T("Nadaje tylko wtedy, gdy musi."), 11: T("Przekazuje dopiero, gdy nikt inny tego nie zrobił."), 12: T("Przekazuje przede wszystkim dla swoich ulubionych węzłów.") };
  var MCROLES = { 1: T("Osoba z aplikacją lub urządzeniem do pisania."), 2: T("Tylko przekazuje wiadomości dalej."), 3: T("Przechowuje rozmowę, do której można dołączyć."), 4: T("Wysyła pomiary.") };
  // One measure: its name, value and judgement, and where it lies between two ends.
  function meter(label, value, at, o) {
    o = o || {};
    var pos = Math.max(0, Math.min(1, at)) * 100;
    return h("div.meter", h("div.m-top", h("span", label), h("b", value)), h("div.m-bar" + (o.level ? "." + o.level : ""), { role: "img", "aria-label": label + ": " + value }, h("i", { style: "width:" + pos + "%" }), o.mark != null && h("u", { style: "left:" + o.mark * 100 + "%" })),
      (o.lo || o.hi || o.word) && h("div.m-ends", h("span", o.lo || ""), o.word && h("em" + (o.level ? "." + o.level : ""), o.word), h("span", o.hi || "")));
  }
  function block(ic, title, help) {
    var p = h("p.note.help", { hidden: true }, help), b = help && h("button.q", { type: "button", "aria-label": T("Objaśnienie: {0}", title), "aria-expanded": "false", onclick: function () { p.hidden = !p.hidden; b.setAttribute("aria-expanded", String(!p.hidden)); } }, icon("info"));
    return h("section.blk", h("h3", icon(ic), h("span", title), b), help && p, Array.prototype.slice.call(arguments, 3));
  }
  function chain(steps) { return h("div.chain", steps.map(function (x, i) { return [i > 0 && h("span.arrow", x.via || "→"), h("span.stop" + (x.me ? ".me" : x.faint ? ".faint" : ""), x.t)]; })); }
  function keyBlocks(k) { return h("div.keyb", k.match(/.{1,8}/g).map(function (x) { return h("span", x); })); }

  function nerdNode(n) {
    var net = n.net, out = [], m = away(n), far = n.hops !== 0, rel = net === "mt" && far ? byByte("mt", ("0" + n.relay.toString(16)).slice(-2)) || (n.relay ? "…" + ("0" + n.relay.toString(16)).slice(-2) : "") : "";
    var lim = snrMin(net, n.p);
    if (n.snr != null) {
      var q0 = quality(net, n.snr, SF[n.p]);
      out.push(block("signal", T("Sygnał"), T("SNR mówi, o ile sygnał jest mocniejszy od szumu. LoRa odczytuje też sygnał słabszy od szumu: przy obecnym profilu do ok. {0} dB (kreska na pasku). RSSI to sama siła sygnału. O jakości odbioru mówi SNR.", fix(lim, 1)),
        meter("SNR", fix(n.snr, 0) + " dB", (n.snr + 20) / 35, { level: q0.level, word: T("{0}, zapas {1} dB", q0.word, fix(Math.max(0, q0.margin), 0)), lo: "−20", hi: "+15", mark: (lim + 20) / 35 }),
        meter("RSSI", fix(n.rssi, 0) + " dBm", (n.rssi + 130) / 100, { lo: T("−130 cicho"), hi: T("−30 tuż obok") }), far && h("p.note", T("Z ostatniego razu, gdy było go słychać bezpośrednio."))));
    }
    out.push(block("route", T("Droga do Ciebie"), net === "mt" ? T("Każdy przeskok to jeden węzeł, który przekazał pakiet dalej. Meshtastic podaje tylko ostatni znak numeru tego, kto nadał jako ostatni, więc nazwa bywa przypuszczeniem.") : T("Każdy przeskok to jeden przekaźnik. Gdy droga jest znana, Twoje wiadomości idą nią wprost, a nie przez całą sieć."),
      chain(n.hops === 0 ? [{ t: nodeName(n) }, { t: T("Ty"), me: true, via: T("bezpośrednio") + " →" }] : [{ t: nodeName(n) }].concat(n.hops > (rel ? 1 : 0) ? [{ t: n.hops < 0 ? T("nie wiadomo ile") : plural(n.hops - (rel ? 1 : 0), "węzeł|węzły|węzłów"), faint: true }] : [], rel ? [{ t: rel }] : [], [{ t: T("Ty"), me: true }])),
      net === "mc" && h("p.note", n.path ? T("Droga Twoich wiadomości do niego:") : T("Droga w drugą stronę nieznana: wiadomość pójdzie przez całą sieć.")),
      net === "mc" && n.path && chain([{ t: T("Ty"), me: true }].concat(n.path.map(function (p) { return { t: byByte("mc", p) || p }; }), [{ t: nodeName(n) }])), n.mqtt && h("p.note", T("Ostatni pakiet przyszedł przez internet (MQTT), nie drogą radiową.")), net === "mt" && traceBox(n)));
    var role = net === "mt" ? ROLES[n.type] : MCROLES[n.type];
    out.push(block("chip", T("Urządzenie"), null, facts([[T("Profil"), n.p], [T("Rola"), T(n.kind)], [T("Model"), n.hw || (net === "mt" ? T("nieznany") : "")], [T("Działa bez przerwy"), n.up ? span(n.up) : ""], [T("Krótkofalowiec"), n.licensed ? T("tak, nie szyfruje") : ""]]), role && n.kind && h("p.note", role),
      n.bat != null && (n.bat > 100 ? h("p.note", T("Zasilanie zewnętrzne") + (n.volt ? ", " + fix(n.volt, 2) + " V" : "") + ".") : meter(T("Bateria"), n.bat + "%" + (n.volt ? " · " + fix(n.volt, 2) + " V" : ""), n.bat / 100, { level: n.bat > 40 ? "ok" : n.bat > 15 ? "warn" : "bad" }))));
    if (n.chu != null) out.push(block("lora", T("Ruch w jego okolicy"), T("Zajętość kanału: przez jaką część czasu ten węzeł słyszy czyjeś nadawanie. Do 25% jest swobodnie, powyżej 50% wiadomości zaczynają ginąć. Własne nadawanie: ile czasu nadaje on sam; w paśmie 869,4–869,65 MHz wolno najwyżej 10%."),
      meter(T("Zajętość kanału"), fix(n.chu, 1) + "%", n.chu / 100, { level: n.chu < 25 ? "ok" : n.chu < 50 ? "warn" : "bad", word: n.chu < 25 ? T("swobodnie") : n.chu < 50 ? T("tłoczno") : T("przeciążony"), lo: "0%", hi: "100%" }),
      meter(T("Własne nadawanie"), fix(n.airu, 1) + "%", n.airu / 10, { level: n.airu < 8 ? "ok" : "warn", lo: "0%", hi: "10% (limit)" }), n.telem && h("p.note", T("Pomiar: {0}.", ago(n.telem)))));
    if (n.temp != null || n.humid != null || n.press != null) out.push(block("sun", T("Czujniki"), null, h("div.minis", n.temp != null && mini(T("Temperatura"), fix(n.temp, 1) + " °C"), n.humid != null && mini(T("Wilgotność"), n.humid + "%"), n.press != null && mini(T("Ciśnienie"), fix(n.press, 0) + " hPa")), n.telem && h("p.note", T("Pomiar: {0}.", ago(n.telem)) + " " + T("Czujnik bywa w obudowie, więc może zawyżać."))));
    if (n.lat != null) out.push(block("pin", T("Położenie"), T("Węzeł sam decyduje, jak dokładnie podaje położenie. Gdy jest zaokrąglone, prawdziwe miejsce leży gdzieś w podanym promieniu."), h("div.minis", m != null && mini(T("Odległość"), dist(m)), m != null && mini(T("Kierunek"), bearing(S.st.pos, n)), n.alt != null && mini(T("Wysokość"), n.alt + " m"), mini(T("Dokładność"), n.pos_err ? "±" + dist(n.pos_err) : net === "mt" ? T("pełna") : T("nie podaje"))),
      facts([[T("Współrzędne"), fix(n.lat, 5) + ", " + fix(n.lon, 5)], [T("Podane"), n.pos_t ? ago(n.pos_t) : ""]])));
    var act0 = h("div.acts"), a = block("clock", T("Aktywność"), T("Lista obejmuje ostatnie 150 pakietów z obu sieci, które urządzenie ma w pamięci. SNR przy pakiecie dotyczy węzła, który nadał go jako ostatni."), facts([[T("Słyszany"), n.heard ? ago(n.heard) : T("zanim urządzenie poznało godzinę")], [T("Pierwszy raz"), n.first ? full(n.first) : ""], [T("Odebrane pakiety"), num(n.packets)], [T("Zegar w ogłoszeniu"), n.advert ? full(n.advert) + (Math.abs(n.advert - n.heard) > 600 && n.heard ? " " + T("(jego zegar się myli)") : "") : ""]]), act0);
    out.push(a);
    api("packets?since=0").then(function (j) {
      var mine = j.packets.filter(function (p) { if (p.net !== net || p.tx || p.st === 3) return false; var d = unhex(p.d); return net === "mt" ? d.length >= 8 && hex8(d[4] | d[5] << 8 | d[6] << 16 | d[7] << 24) === n.key : packet(p).who === nodeName(n); }).slice(-6).reverse();
      add(act0, mine.length ? mine.map(function (p) { var r = packet(p); return h("div.act", h("span", p.t ? hm(p.t) : ""), h("b", p.st === 2 ? T("powtórzony") : r.what || T("pakiet")), h("span", r.hops >= 0 ? hops(r.hops) : ""), h("span", "SNR " + fix(p.snr, 0))); }) : h("p.note", T("Wśród ostatnich pakietów nie ma żadnego od niego.")));
    }).catch(quiet);
    out.push(block("key", T("Tożsamość"), T("Numer i klucz publiczny rozpoznają węzeł w sieci; nazwę może mieć każdy taką samą. Porównaj klucz z właścicielem, jeśli chcesz mieć pewność, że piszesz do właściwej osoby."), facts([[T("Numer"), n.id, true], [T("Skrót nazwy"), n.short]]), n.pub ? [h("p.note", T("Klucz publiczny")), keyBlocks(n.pub)] : h("p.note", T("Nie ogłosił jeszcze klucza, więc nie można do niego pisać prywatnie.")), n.key_diff && h("p.note.bad", T("Uwaga: później ogłosił inny klucz. W użyciu jest pierwszy."))));
    return out;
  }
  function mini(t, v) { return h("div.mini", h("span", t), h("b", v)); }

  function drawNode(n) {
    var net = n.net, N = nerd(), m = away(n), body = [], acts = [];
    body.push(h("p.dim", [NETS[net], two() && n.p, T(n.kind), n.id].filter(Boolean).join(" · ")));
    if (N) body.push(h("div.blks", nerdNode(n)));
    else body.push(facts([
      [T("Słyszany"), n.heard ? ago(n.heard) + " (" + clock(n.heard) + ")" : ""], [T("Droga"), hops(n.hops)],
      n.hops === 0 && n.snr != null && [T("Sygnał"), quality(net, n.snr, SF[n.p]).word], [T("Odległość"), m != null ? dist(m) + ", " + bearing(S.st.pos, n) : ""],
      n.alt != null && [T("Wysokość"), n.alt + " m"], [T("Bateria"), battery(n)], n.temp != null && [T("Temperatura"), fix(n.temp, 1) + " °C"], n.humid != null && [T("Wilgotność"), n.humid + "%"], n.press != null && [T("Ciśnienie"), fix(n.press, 0) + " hPa"],
      [T("Urządzenie"), n.hw], n.mqtt && [T("Droga pakietu"), T("przez internet (MQTT)")], n.key_diff && [T("Uwaga"), T("ogłosił później inny klucz; w użyciu jest pierwszy")]
    ]));
    var node = function (a, text) { return function () { act("node", { net: net, key: n.key, act: a }, text).then(function () { return loadNodes(net, true); }).then(function () { var x = nodeBy(net, n.key); if (x && !$("sheet").hidden) drawNode(x); else closeSheet(); if (S.view && S.view.refresh) S.view.refresh(); }).catch(quiet); }; };
    acts.push(btn(n.fav ? T("Usuń z ulubionych") : T("Ulubiony"), n.fav ? "star_fill" : "star", node(n.fav ? "unfav" : "fav")));
    acts.push(btn(n.mute ? T("Włącz powiadomienia") : T("Wycisz"), n.mute ? "volume" : "volume_off", node(n.mute ? "unmute" : "mute")));
    if (n.lat != null) acts.push(btn(T("Na mapie"), "pin", function () { closeSheet(); mapPick = net + ":" + n.key; go("mapa"); }));
    if (net === "mt") {
      acts.push(btn(T("Zapytaj o dane"), "user", node("info", T("Wysłano pytanie o nazwę i klucz"))));
      if (N) acts.push(btn(T("O pozycję"), "locate", node("position", T("Wysłano pytanie o pozycję"))), btn(T("O telemetrię"), "chip", node("telemetry", T("Wysłano pytanie o telemetrię"))));
    } else if (n.path) acts.push(btn(T("Zapomnij drogę"), "route", node("path", T("Następna wiadomość pójdzie przez całą sieć"))));
    if (N && n.pub) acts.push(btn(T("Kopiuj klucz"), "key", function () { copy(n.pub, T("Klucz skopiowany")); }));
    if (N && net === "mc" && n.pub) acts.push(btn(T("Link kontaktu"), "link", function () { copy("meshcore://contact/add?" + q({ name: n.name, public_key: n.pub, type: n.type }), T("Link skopiowany")); }));
    acts.push(btn(T("Usuń z listy"), "trash", function () { sure(T("Usunąć węzeł?"), T("{0} zniknie z listy razem z kluczem. Wróci, gdy znów się ogłosi.", nodeName(n)), T("Usuń"), node("forget", T("Węzeł usunięty"))); }));
    body.push(h("div.sheet-acts", acts));
    sheet(nodeName(n), body, n.can_write && [btn(T("Napisz"), "chat", function () { closeSheet(); openRoom(net, "dm:" + n.key); }, "primary")]);
  }
  var traceTimer = 0;
  function traceBox(n) {
    var box = h("div.trace");
    function draw(t) {
      box.textContent = "";
      var mine = t && t.node === n.key;
      add(box, h("b", T("Dokładna trasa (traceroute)")));
      if (mine && t.waiting) add(box, h("span", T("Czekam na odpowiedź, do minuty…")));
      else if (mine && t.done) t.ways.forEach(function (w, k) {
        if (k === 1 && !w.nodes.length && !w.snr.length) { add(box, h("span", t.snr ? T("Powrót: SNR {0} dB u nas", fix(t.snr, 1)) : T("Powrót: brak danych"))); return; }
        var names = [k ? nodeName(n) : T("Ty")].concat(w.nodes.map(function (x) { var y = nodeBy("mt", x); return y ? nodeName(y) : "!" + x; }), [k ? T("Ty") : nodeName(n)]);
        add(box, h("span", (k ? T("Z powrotem:") : T("Tam:")) + " " + names.map(function (x, i) { return x + (i && w.snr[i - 1] != null ? " (" + fix(w.snr[i - 1], 1) + " dB)" : ""); }).join(" → ")));
      });
      else if (mine && t.asked) add(box, h("span", T("Brak odpowiedzi. Węzeł może być poza zasięgiem albo nie odpowiadać na takie pytania.")));
      add(box, btn(T("Sprawdź trasę"), "route", function () { act("node", { net: "mt", key: n.key, act: "trace" }).then(load).catch(quiet); }));
      clearTimeout(traceTimer);
      if (mine && t.waiting) traceTimer = setTimeout(load, 1500);
    }
    function load() { if (!document.contains(box) && box.dataset.on) return; box.dataset.on = "1"; api("trace").then(draw).catch(function () { draw(null); }); }
    draw(null);
    load();
    return box;
  }

  // ---------------------------------------------------------------- views

  var views = {};
  function netSeg(withAll) {
    var box = h("div.seg.net-seg");
    function draw() {
      box.textContent = "";
      (withAll ? ["all", "mt", "mc"] : ["mt", "mc"]).forEach(function (id) {
        var n = netOf(id), on = withAll ? mapNet === id : S.net === id;
        add(box, h("button" + (on ? ".on" : ""), { type: "button", "aria-pressed": String(on), onclick: function () {
          if (withAll) { mapNet = id; } else { S.net = id; stored("net", id); }
          S.view.netChanged();
        } }, NETS[id] || T("Obie"), !withAll && n && n.unread ? h("b.badge", n.unread > 999 ? "999+" : n.unread) : null));
      });
    }
    draw();
    box.draw = draw;
    return box;
  }

  // ---- chat

  var ST = ["", T("Wysyłanie…"), T("Nadano"), T("Nadano, przekazana dalej"), T("Dostarczona"), T("Brak potwierdzenia (mogła dotrzeć)"), T("Nie wysłano")];
  var EMOJI = ["👍", "❤️", "😂", "😮", "😢", "🙏"];
  var room = null;
  function openRoom(net, c) { S.net = net; stored("net", net); location.hash = "#/czat/" + net + "/" + c; }
  views.czat = function (root, arg) {
    var seg = netSeg(), convs = h("div.card.mesh-convs"), head = h("div.mesh-room-head"), msgs = h("div.mesh-msgs", { "aria-live": "polite" });
    var replyBox = h("div.mesh-reply", { hidden: true }), input = h("textarea.field", { rows: 1, enterkeyhint: "send", placeholder: T("Napisz wiadomość"), "aria-label": T("Napisz wiadomość") });
    var count = h("span.mesh-count"), sendBtn = h("button.btn.primary", { type: "submit" }, icon("send"), h("span", T("Wyślij")));
    var form = h("form.mesh-compose", { autocomplete: "off" }, input, count, sendBtn);
    var hintBox = h("p.note.warn.mesh-hint", { hidden: true });
    var box = h("div.mesh-chat", convs, h("div.card.mesh-room", head, msgs, replyBox, hintBox, form));
    var reply = null, sig = "", sending = false, loadedVer = -1, loading = false, again = false;
    add(root, [seg, box]);

    function last(m) { return !m ? T("Brak wiadomości") : (m.own ? T("Ty") + ": " : m.who && !/^dm/.test(m.c || "") ? m.who + ": " : "") + (m.rx ? T("reakcja {0}", m.text) : m.text); }
    function row(c, ic, name) {
      var on = room && room.net === S.net && room.c === c.c;
      return h("a.conv" + (on ? ".on" : "") + (c.unread ? ".unread" : ""), { href: "#/czat/" + S.net + "/" + c.c }, icon(ic),
        h("span.t", h("div.nm2", h("b", name || T("(bez nazwy)")), S.net === "mt" && /^dm:/.test(c.c) && two() && prof(profiles()[c.slot || 0].name)), h("span", last(c.last))),
        h("span.end", c.last && h("span.when", clock(c.last.t)), c.unread ? h("b.badge", c.unread > 999 ? "999+" : c.unread) : c.mute ? icon("volume_off", "muted") : null));
    }
    function drawConvs() {
      var n = netOf();
      if (!n) return;
      var P = S.net === "mt" ? profiles() : [];
      var s = JSON.stringify([S.net, n.chans, n.dms, room && room.c, P.map(function (p) { return [p.name, p.ok]; })]);
      if (s === sig) return;
      sig = s;
      var top = convs.scrollTop;
      convs.textContent = "";
      add(convs, h("div.convs-head", btn(T("Szukaj"), "search", searchSheet), btn(T("Nowa"), "plus", newSheet)));
      // Two profiles: the channels of each under its name.
      if (P.length > 1) P.forEach(function (p, i) {
        add(convs, [h("h3", h("i.key." + (i ? "mt2" : "mt")), T("Kanały") + " · " + p.name), !p.ok && h("p.note.warn", S.st.up < 60 ? T("Ten profil dopiero się uruchamia.") : T("Ten profil nie działa: zabrakło pamięci. Uruchom urządzenie ponownie.")),
          n.chans.filter(function (c) { return c.slot === i; }).map(function (c) { return row(c, "hash", c.name); })]);
      });
      else add(convs, [h("h3", T("Kanały")), n.chans.map(function (c) { return row(c, "hash", c.name); })]);
      var dms = n.dms.slice();
      if (room && room.net === S.net && /^dm:/.test(room.c) && !dms.some(function (d) { return d.c === room.c; })) dms.unshift({ c: room.c, slot: room.slot, name: room.title || room.c.slice(3), unread: 0 });
      add(convs, h("h3", T("Prywatne")));
      add(convs, dms.length ? dms.map(function (c) { return row(c, "user", c.name); }) : h("p.note", T("Rozmowę prywatną zaczniesz z listy węzłów.")));
      convs.scrollTop = top;
    }
    function drawHead() {
      head.textContent = "";
      if (!room) return;
      var dm = /^dm:/.test(room.c);
      add(head, [h("a.icon-btn.mesh-room-back", { href: "#/czat", "aria-label": T("Rozmowy") }, icon("chevron_left")), h("div.mesh-room-icon", icon(dm ? "user" : "hash")),
        h("div.grow.mesh-room-title", h("b", room.title || ""), h("div.line", room.title !== roomProfile() && prof(roomProfile()), h("span", [nerd() && room.id, T(room.sub || "")].filter(Boolean).join(" · ")))),
        dm && iconBtn("info", T("Szczegóły węzła"), function () { showNode(room.net, room.c.slice(3)); }), iconBtn("sliders", T("Opcje rozmowy"), roomSheet)]);
    }
    function roomProfile() { var p = room && room.net === "mt" && profiles()[room.slot || 0]; return p ? p.name : ""; }
    function who(m) { return m.own ? T("Ty") : m.who || T("(bez nazwy)"); }
    function textInto(b, t) {
      var re = /@\[([^\]]{1,40})\]|(https?:\/\/[^\s<>"]+)/g, at = 0, x;
      while ((x = re.exec(t))) {
        if (x.index > at) add(b, t.slice(at, x.index));
        add(b, x[1] ? h("span.mention", "@" + x[1]) : h("a", { href: x[2], target: "_blank", rel: "noopener noreferrer" }, x[2]));
        at = re.lastIndex;
      }
      if (at < t.length) add(b, t.slice(at));
    }
    function bubble(m, by, reacts) {
      var r = h("div.msg" + (m.own ? ".own" : "")), b = h("div.bubble"), mt = room.net === "mt", N = nerd();
      if (m.pk) r.dataset.pk = m.pk;
      if (!m.own && !/^dm:/.test(room.c)) add(b, m.peer !== "00000000" ? h("button.who", { type: "button", onclick: function (e) { e.stopPropagation(); showNode(room.net, m.peer); } }, who(m)) : h("span.who", who(m)));
      if (m.re) {
        var t = by[m.re];
        add(b, t ? h("button.quote", { type: "button", onclick: function (e) { e.stopPropagation(); jump(m.re); } }, h("b", who(t)), h("span", t.text)) : h("div.quote", h("span", T("Odpowiedź na wcześniejszą wiadomość"))));
      }
      textInto(b, m.text);
      if (N) add(b, h("span.raw", ["#" + m.uid, m.pk && T("pakiet {0}", m.pk), m.p, !m.own && "SNR " + m.snr + " RSSI " + m.rssi, m.mct && T("czas nadawcy {0}", full(m.mct)), bytes(m.text) + " B"].filter(Boolean).join(" · ")));
      b.addEventListener("click", function (e) {
        if (e.target.closest("a, button") || String(window.getSelection())) return;
        var open = r.querySelector(".msg-acts");
        msgs.querySelectorAll(".msg-acts").forEach(function (x) { x.remove(); });
        if (open) return;
        var a = h("div.msg-acts");
        if (mt && m.pk && room.can) EMOJI.forEach(function (x) { add(a, h("button.emo", { type: "button", "aria-label": T("Reakcja {0}", x), onclick: function () { a.remove(); act("send", { net: room.net, c: room.c, text: x, reply: m.pk, reaction: true }).then(function () { load(); }).catch(quiet); } }, x)); });
        if (room.can && (mt ? m.pk : !m.own && m.who)) add(a, btn(T("Odpowiedz"), "chat", function () {
          a.remove();
          if (mt) { reply = { pk: m.pk, who: who(m), text: m.text }; drawReply(); } else input.value = "@[" + m.who + "] " + input.value.replace(/^@\[[^\]]*\] /, "");
          compose(); input.focus();
        }));
        add(a, btn(T("Kopiuj"), "file", function () { a.remove(); copy(m.text); }));
        add(a, btn(T("Usuń"), "trash", function () { act("delmsg", { net: room.net, uid: m.uid }, T("Wiadomość usunięta")).then(function () { room.all = room.all.filter(function (x) { return x.uid !== m.uid; }); draw(); }).catch(quiet); }, "danger"));
        add(r, a);
        a.scrollIntoView({ block: "nearest" });
      });
      add(r, b);
      if (m.pk && reacts[m.pk]) {
        var g = {}, rs = h("div.reacts");
        reacts[m.pk].forEach(function (x) { (g[x.text] = g[x.text] || []).push(who(x)); });
        Object.keys(g).forEach(function (e) { add(rs, h("span.react", { title: g[e].join(", ") }, h("span.e", e), h("span", g[e].length > 2 ? g[e].length : g[e].join(", ")))); });
        add(r, rs);
      }
      add(r, h("div.meta" + (m.st > 4 ? ".warn" : ""), (m.own ? [clock(m.t), m.st === 2 && /^dm:/.test(room.c) ? T("Nadano, czeka na potwierdzenie") : ST[m.st]]
        : [m.t ? clock(m.t) : T("przed ustawieniem zegara"), hops(m.hops), m.hops === 0 && "SNR " + m.snr + " dB"]).concat(m.p && m.p !== roomProfile() ? m.p : "").filter(Boolean).join(" · ")));
      if (m.st > 4) add(r, h("button.btn.again", { type: "button", onclick: function () { this.disabled = true; act("resend", { net: room.net, uid: m.uid }).then(load).catch(load); } }, icon("refresh"), T("Wyślij ponownie")));
      return r;
    }
    function jump(pk) { var t = msgs.querySelector('[data-pk="' + pk + '"]'); if (t) { t.scrollIntoView({ block: "center", behavior: "smooth" }); t.classList.remove("flash"); void t.offsetWidth; t.classList.add("flash"); } }
    function draw(how) {
      var R = room, end = msgs.scrollHeight - msgs.scrollTop - msgs.clientHeight < 90, from = msgs.scrollHeight - msgs.scrollTop, by = {}, reacts = {}, d0 = "";
      msgs.textContent = "";
      add(msgs, h("div.mesh-older", R.more && btn(T("Wcześniejsze wiadomości"), "clock", older)));
      R.all.forEach(function (m) { if (m.rx) (reacts[m.re] = reacts[m.re] || []).push(m); else if (m.pk) by[m.pk] = m; });
      R.all.forEach(function (m) {
        if (m.rx && by[m.re]) return;
        var d = m.t ? day(m.t) : "";
        if (d && d !== d0) { add(msgs, h("div.mesh-day", d)); d0 = d; }
        add(msgs, m.rx ? h("div.msg-note" + (m.own ? ".own" : ""), T("{0} {1}: reakcja na wcześniejszą wiadomość", m.text, who(m))) : bubble(m, by, reacts));
      });
      if (!R.all.length) add(msgs, h("p.mesh-empty", /^dm:/.test(R.c) ? T("Brak wiadomości w tej rozmowie.") : T("Na tym kanale nie było jeszcze wiadomości. Urządzenie słucha cały czas, także gdy strona jest zamknięta.")));
      msgs.scrollTop = how === "end" || (how !== "older" && end) ? msgs.scrollHeight : msgs.scrollHeight - from;
    }
    function merge(R, list) { var k = {}; R.all.concat(list).forEach(function (m) { k[m.uid] = m; }); R.all = Object.keys(k).map(function (u) { return k[u]; }).sort(function (a, b) { return a.uid - b.uid; }); }
    function load(first) {
      var R = room;
      if (!R) return;
      if (loading) { again = true; return; }
      loading = true;
      api("msgs?" + q({ net: R.net, c: R.c })).then(function (j) {
        if (room !== R) return;
        loadedVer = j.msg_ver;
        R.title = j.title; R.id = j.id; R.slot = j.slot; R.sub = j.sub; R.can = j.can_write; R.mute = j.mute;
        if (first) R.more = j.more;
        var old = JSON.stringify(R.all);
        merge(R, j.msgs);
        drawHead();
        if (first || old !== JSON.stringify(R.all)) draw(first ? "end" : "");
        compose();
        var n = netOf(R.net), c = n && n.chans.concat(n.dms).filter(function (x) { return x.c === R.c; })[0];
        if (c && c.unread && !document.hidden) api("read", { net: R.net, c: R.c }).then(function () { poll(true); }).catch(quiet);
      }).catch(function (e) { if (room === R && first) { msgs.textContent = ""; add(msgs, h("p.mesh-empty", e.message)); } }).then(function () { loading = false; if (again) { again = false; load(); } });
    }
    function older() {
      var R = room;
      api("msgs?" + q({ net: R.net, c: R.c, before: R.all[0].uid })).then(function (j) { if (room === R) { R.more = j.more; merge(R, j.msgs); draw("older"); } }).catch(function (e) { toast(e.message); });
    }
    function drawReply() {
      replyBox.hidden = !reply;
      replyBox.textContent = "";
      if (reply) add(replyBox, [h("div.t", h("b", T("Odpowiedź do: {0}", reply.who)), h("span", reply.text)), iconBtn("close", T("Anuluj odpowiedź"), function () { reply = null; drawReply(); })]);
    }
    function compose() {
      var n = netOf(room && room.net), p0 = room && room.net === "mt" && profiles()[room.slot || 0], max = p0 && p0.text_max || (n ? n.text_max : 200), used = bytes(input.value), tx = S.st && S.st.tx, ok = room && room.can && S.st.radio && tx;
      var sf = room && (room.net === "mt" ? SF[roomProfile()] : n && n.sf);
      count.textContent = used + "/" + max + (nerd() && sf && used ? " · " + fix(textAir(room.net, sf, used), 2) + " s" : "");
      hintBox.hidden = used <= max;
      hintBox.textContent = p0 && p0.sf === 11 ? T("W LongFast jedna wiadomość może mieć do {0} bajtów: dłuższe gubią się po drodze. Podziel ją na dwie.", max) : T("Wiadomość może mieć do {0} bajtów. Podziel ją na dwie.", max);
      count.title = T("Długość w bajtach; w trybie nerd także czas nadawania");
      count.classList.toggle("over", used > max);
      form.classList.toggle("off", !ok);
      input.disabled = !ok;
      input.placeholder = !tx ? T("Wybierz kraj w ustawieniach, żeby nadawać") : room && !room.can ? T("Nie można tu pisać") : two() && roomProfile() ? T("Napisz przez {0}", roomProfile()) : T("Napisz wiadomość");
      sendBtn.disabled = !ok || sending || !input.value.trim() || used > max;
      input.style.height = "48px";
      input.style.height = Math.min(140, input.scrollHeight + 4) + "px";
    }
    form.addEventListener("submit", function (e) {
      e.preventDefault();
      if (sendBtn.disabled) return;
      var b = { net: room.net, c: room.c, text: input.value.trim() };
      if (reply) b.reply = reply.pk;
      sending = true; compose();
      act("send", b).then(function () { input.value = ""; reply = null; drawReply(); load(); msgs.scrollTop = msgs.scrollHeight; }).catch(quiet).then(function () { sending = false; compose(); input.focus(); });
    });
    input.addEventListener("input", compose);
    input.addEventListener("keydown", function (e) { if (e.key === "Enter" && !e.shiftKey && !e.isComposing) { e.preventDefault(); form.requestSubmit(); } });
    function roomSheet() {
      var R = room, dm = /^dm:/.test(R.c);
      sheet(R.title, h("div.sheet-acts",
        btn(R.mute ? T("Włącz powiadomienia") : T("Wycisz"), R.mute ? "volume" : "volume_off", function () { closeSheet(); (dm ? act("node", { net: R.net, key: R.c.slice(3), act: R.mute ? "unmute" : "mute" }) : act("chan", { net: R.net, mute: +R.c.slice(3) })).then(function () { load(); }).catch(quiet); }),
        btn(T("Zapisz do pliku"), "download", function () { closeSheet(); exportRoom(R); }),
        btn(T("Usuń rozmowę"), "trash", function () { sure(T("Usunąć wiadomości?"), T("Wszystkie zapisane wiadomości tej rozmowy znikną z urządzenia.") + (dm ? "" : " " + T("Kanał zostanie.")), T("Usuń"), function () { act("delconv", { net: R.net, c: R.c }, T("Usunięto")).then(function () { R.all = []; R.more = false; draw("end"); }).catch(quiet); }); })));
    }
    function exportRoom(R) {
      var all = [];
      toast(T("Zbieram wiadomości…"));
      (function next(before) {
        api("msgs?" + q({ net: R.net, c: R.c, n: 100, before: before || 0 })).then(function (j) {
          all = j.msgs.concat(all);
          if (j.more && j.msgs.length) { next(j.msgs[0].uid); return; }
          save("multimesh-" + R.net + "-" + (R.title || T("rozmowa")).replace(/[^\w-]+/g, "_") + ".json", JSON.stringify({ network: NETS[R.net], conversation: R.title, messages: all }, null, 1));
        }).catch(function (e) { toast(e.message); });
      })(0);
    }
    function searchSheet() {
      var i = h("input.field", { type: "search", placeholder: T("Szukaj w wiadomościach") }), out = h("div"), t = 0;
      i.addEventListener("input", function () {
        clearTimeout(t);
        t = setTimeout(function () {
          if (bytes(i.value.trim()) < 2) { out.textContent = ""; return; }
          api("search?" + q({ q: i.value.trim() })).then(function (j) {
            out.textContent = "";
            add(out, j.found.length ? j.found.sort(function (a, b) { return b.m.t - a.m.t; }).map(function (f) {
              return h("a.conv", { href: f.m.c ? "#/czat/" + f.net + "/" + f.m.c : "#/czat", onclick: closeSheet }, icon(/^dm/.test(f.m.c) ? "user" : "hash"), h("span.t", h("b", who(f.m) + " · " + (f.m.cn || NETS[f.net]) + (two() && f.m.p && f.m.p !== f.m.cn ? " · " + f.m.p : "")), h("span", f.m.text)), h("span.end", h("span.when", clock(f.m.t))));
            }) : h("p.note", T("Nic nie znaleziono.")));
          }).catch(function (e) { toast(e.message); });
        }, 350);
      });
      sheet(T("Szukaj"), [i, out]);
    }
    function newSheet() {
      var i = h("input.field", { type: "search", placeholder: T("Nazwa lub identyfikator węzła") }), out = h("div"), net = S.net;
      function list() {
        var t = i.value.trim().toLowerCase();
        out.textContent = "";
        var l = (S.nodes[net] || []).filter(function (n) { return n.can_write && (nodeName(n) + " " + n.id).toLowerCase().indexOf(t) >= 0; }).slice(0, 60);
        add(out, l.length ? l.map(function (n) { return h("a.conv", { href: "#/czat/" + net + "/dm:" + n.key, onclick: closeSheet }, icon("user"), h("span.t", h("b", nodeName(n)), h("span", [two() && n.p, n.id, hops(n.hops), ago(n.heard)].filter(Boolean).join(" · ")))); })
          : h("p.note", T("Prywatnie napiszesz tylko do węzłów, które ogłosiły swój klucz.")));
      }
      i.addEventListener("input", list);
      loadNodes(net).then(list).catch(function (e) { toast(e.message); });
      sheet(T("Nowa rozmowa: {0}", NETS[net]), [i, out], [btn(T("Dodaj kanał"), "hash", function () { closeSheet(); go("ustawienia"); })]);
    }
    function open(a) {
      var m = /^(mt|mc)\/((?:ch|dm):[0-9a-f]+)$/.exec(a || "");
      if (m) { if (!room || room.net !== m[1] || room.c !== m[2]) { S.net = m[1]; room = { net: m[1], c: m[2], all: [], more: false, title: "", can: false }; reply = null; drawReply(); input.value = ""; msgs.textContent = ""; drawHead(); load(true); } }
      else if (window.innerWidth > 760 && netOf()) { room = null; location.replace("#/czat/" + S.net + "/ch:0"); return; }
      else { room = null; drawHead(); msgs.textContent = ""; }
      box.classList.toggle("room-open", !!room);
      document.body.classList.toggle("room", !!room);
      sig = ""; seg.draw(); drawConvs(); compose();
    }
    open(arg);
    return {
      arg: open, netChanged: function () { location.hash = "#/czat"; open(null); },
      state: function () { seg.draw(); drawConvs(); compose(); if (room ? S.st.msg_ver !== loadedVer : window.innerWidth > 760 && location.hash.split("/").length < 3) room ? load() : open(null); },
      refresh: function () { sig = ""; drawConvs(); if (room) { drawHead(); draw(); } },
      close: function () { room = null; document.body.classList.remove("room"); }
    };
  };

  // ---- nodes

  views.wezly = function (root) {
    var seg = netSeg(), i = h("input.field", { type: "search", placeholder: T("Szukaj: nazwa, identyfikator, urządzenie"), "aria-label": T("Szukaj węzła") });
    var sort = h("select.field", { "aria-label": T("Kolejność") }, [["heard", T("Ostatnio słyszane")], ["name", T("Nazwa")], ["dist", T("Odległość")], ["hops", T("Przeskoki")], ["snr", T("Siła sygnału")], ["packets", T("Liczba pakietów")]].map(function (o) { return h("option", { value: o[0] }, o[1]); }));
    var only = h("select.field", { "aria-label": T("Które") }, [["all", T("Wszystkie")], ["fav", T("Ulubione")], ["direct", T("Słyszane wprost")], ["day", T("Z ostatniej doby")], ["pos", T("Z pozycją")], ["write", T("Do których mogę pisać")]].concat(two() ? profiles().map(function (p) { return ["p:" + p.name, T("Profil {0}", p.name)]; }) : []).map(function (o) { return h("option", { value: o[0] }, o[1]); }));
    var note = h("p.note", { style: "margin:4px 4px 10px" }), list = h("div.card.list", { style: "padding:6px" }), shown = 100;
    add(root, [seg, h("div.nodes-head", i, only, sort), note, list]);
    function draw() {
      var all = S.nodes[S.net] || [], t = i.value.trim().toLowerCase(), o = only.value, N = nerd();
      var l = all.filter(function (n) {
        return (!t || [n.name, n.short, n.id, n.hw, T(n.kind)].join(" ").toLowerCase().indexOf(t) >= 0) &&
          (o === "all" || (o === "fav" ? n.fav : o === "direct" ? n.hops === 0 : o === "day" ? n.heard > now() - 86400 : o === "pos" ? n.lat != null : o.slice(0, 2) === "p:" ? n.p === o.slice(2) : n.can_write));
      });
      var far = function (n) { var m = away(n); return m == null ? 1e12 : m; };
      var by = { heard: function (a, b) { return b.heard - a.heard; }, name: function (a, b) { return nodeName(a).localeCompare(nodeName(b), "pl"); }, dist: function (a, b) { return far(a) - far(b); },
        hops: function (a, b) { return (a.hops < 0 ? 99 : a.hops) - (b.hops < 0 ? 99 : b.hops) || b.heard - a.heard; }, snr: function (a, b) { return (b.snr == null ? -99 : b.snr) - (a.snr == null ? -99 : a.snr); }, packets: function (a, b) { return b.packets - a.packets; } }[sort.value];
      l.sort(function (a, b) { return b.fav - a.fav || by(a, b); });
      note.textContent = plural(all.length, "węzeł|węzły|węzłów") + (l.length !== all.length ? ", " + T("pokazano {0}", l.length) : "") + ". " + (S.st && !S.st.pos && sort.value === "dist" ? T("Ustaw swoje położenie w ustawieniach, żeby liczyć odległości.") : T("Usłyszane przez to urządzenie."));
      list.textContent = "";
      l.slice(0, shown).forEach(function (n) {
        var m = away(n);
        add(list, h("div.node-row", h("button.open", { type: "button", onclick: function () { drawNode(n); } }, icon(net0(n) ? "signal" : "user", "ico"),
          h("span.grow", h("span.nm", h("span", nodeName(n)), n.short && S.net === "mt" && h("small.tag", n.short), prof(n.p), n.fav && icon("star_fill", "ico star")),
            h("span.meta", n.hops === 0 ? h("b", T("bezpośrednio")) : hops(n.hops), [T(n.kind), m != null && dist(m), battery(n), ago(n.heard), N && n.snr != null && "SNR " + n.snr, N && T("{0} pak.", num(n.packets)), N && n.id].filter(Boolean).map(function (x) { return " · " + x; })))),
          n.can_write && iconBtn("chat", T("Napisz do: {0}", nodeName(n)), function () { openRoom(S.net, "dm:" + n.key); })));
      });
      if (!l.length) add(list, h("p.mesh-empty", all.length ? T("Żaden węzeł nie pasuje.") : T("Jeszcze nikogo nie słychać. Węzły ogłaszają się co kilka godzin.")));
      if (l.length > shown) add(list, btn(T("Pokaż więcej ({0})", l.length - shown), null, function () { shown += 200; draw(); }, "wide"));
    }
    function net0(n) { return n.net === "mc" ? n.type === 2 || n.type === 3 : n.type === 2 || n.type === 3 || n.type === 4 || n.type === 11; }
    function load(force) { loadNodes(S.net, force).then(draw).catch(function (e) { note.textContent = e.message; }); }
    [i, sort, only].forEach(function (x) { x.addEventListener("input", function () { shown = 100; draw(); }); });
    if (S.nodes[S.net]) draw();
    load();
    return { netChanged: function () { seg.draw(); draw(); load(); }, state: function () { seg.draw(); load(); }, refresh: draw };
  };

  // ---- map

  var mapNet = "all", mapPick = null, V = null;
  views.mapa = function (root) {
    var seg = netSeg(true), layer = h("div.map-layer"), marks = h("div.map-layer"), card = h("div.card.map-card", { hidden: true }), empty = h("div.map-empty", { hidden: true });
    var box = h("div.map.dark", layer, marks, empty, h("div.zoom", iconBtn("plus", T("Przybliż"), function () { zoom(1); }), iconBtn("minus", T("Oddal"), function () { zoom(-1); }), iconBtn("locate", T("Pokaż wszystkie"), fit)), card, h("div.map-attr", "© ", h("a", { href: "https://www.openstreetmap.org/copyright", target: "_blank", rel: "noopener" }, "OpenStreetMap")));
    var tiles = {}, missed = 0, got = 0, ptr = {}, pinch = 0, moved = 0, raf = 0;
    add(root, [seg, box]);
    var X = function (lon, z) { return (lon + 180) / 360 * 256 * Math.pow(2, z); };
    var Y = function (lat, z) { var s = Math.sin(Math.max(-85, Math.min(85, lat)) * Math.PI / 180); return (0.5 - Math.log((1 + s) / (1 - s)) / (4 * Math.PI)) * 256 * Math.pow(2, z); };
    function nodes() { return (mapNet === "all" ? ["mt", "mc"] : [mapNet]).reduce(function (a, n) { return a.concat(S.nodes[n] || []); }, []).filter(function (n) { return n.lat != null; }); }
    function schedule() { if (!raf) raf = requestAnimationFrame(function () { raf = 0; draw(); }); }
    function fit() {
      var p = nodes().map(function (n) { return [n.lat, n.lon]; });
      if (S.st && S.st.pos) p.push([S.st.pos.lat, S.st.pos.lon]);
      if (!p.length) { V = V || { x: X(19.2, 6), y: Y(52.1, 6), z: 6 }; schedule(); return; }
      // The middle nine tenths: one node with a wrong position must not shrink the map to the globe.
      var cut = function (k) { var a = p.map(function (x) { return x[k]; }).sort(function (x, y) { return x - y; }), c = Math.floor(a.length * 0.05); return [a[c], a[a.length - 1 - c]]; };
      var la = cut(0), lo = cut(1), w = box.clientWidth - 80, t = box.clientHeight - 80, z = 15;
      while (z > 3 && (X(lo[1], z) - X(lo[0], z) > w || Y(la[0], z) - Y(la[1], z) > t)) z--;
      V = { z: z, x: (X(lo[0], z) + X(lo[1], z)) / 2, y: (Y(la[0], z) + Y(la[1], z)) / 2 };
      schedule();
    }
    function zoom(d, cx, cy) {
      var z = Math.max(3, Math.min(18, V.z + d)), k = Math.pow(2, z - V.z);
      cx = cx == null ? 0 : cx - box.clientWidth / 2; cy = cy == null ? 0 : cy - box.clientHeight / 2;
      V.x = (V.x + cx) * k - cx; V.y = (V.y + cy) * k - cy; V.z = z;
      schedule();
    }
    function draw() {
      var w = box.clientWidth, t = box.clientHeight, ox = V.x - w / 2, oy = V.y - t / 2, n = Math.pow(2, V.z), keep = {};
      if (S.st && S.st.tiles) for (var x = Math.floor(ox / 256); x * 256 < ox + w; x++) for (var y = Math.max(0, Math.floor(oy / 256)); y * 256 < oy + t && y < n; y++) {
        var id = V.z + "/" + (((x % n) + n) % n) + "/" + y, k = id + "@" + x;
        keep[k] = 1;
        if (!tiles[k]) {
          tiles[k] = h("img", { alt: "", src: "https://tile.openstreetmap.org/" + id + ".png" });
          tiles[k].onload = function () { got++; note(); };
          tiles[k].onerror = function () { missed++; this.style.display = "none"; note(); };
          add(layer, tiles[k]);
        }
        tiles[k].style.transform = "translate(" + Math.round(x * 256 - ox) + "px," + Math.round(y * 256 - oy) + "px)";
      }
      Object.keys(tiles).forEach(function (k) { if (!keep[k]) { tiles[k].remove(); delete tiles[k]; } });
      marks.textContent = "";
      var used = {}, boxes = [], dots = [], l = nodes().sort(function (a, b) { return (b.net + ":" + b.key === mapPick) - (a.net + ":" + a.key === mapPick) || b.fav - a.fav || (a.hops || 99) - (b.hops || 99) || b.heard - a.heard; });
      l.forEach(function (a) { dots.push([X(a.lon, V.z) - ox, Y(a.lat, V.z) - oy]); });
      l.forEach(function (a) {
        var px = X(a.lon, V.z) - ox, py = Y(a.lat, V.z) - oy, pick = a.net + ":" + a.key === mapPick;
        if (px < -20 || py < -20 || px > w + 20 || py > t + 20) return;
        var cell = Math.round(px / 9) + ":" + Math.round(py / 9);
        if (used[cell] && !pick) return;
        used[cell] = 1;
        var label = a.net === "mt" && a.short ? a.short : nodeName(a), lw = Math.min(170, 14 + label.length * 7.5);
        var free = pick || ((V.z >= 11 || l.length < 40) && !boxes.some(function (b) { return px + 10 < b[0] + b[2] && px + 10 + lw > b[0] && Math.abs(py - b[1]) < 21; }) && !dots.some(function (b) { return b[0] > px + 4 && b[0] < px + 14 + lw && Math.abs(py - b[1]) < 14; }));
        if (free) boxes.push([px + 10, py, lw]);
        add(marks, h("button.mk." + a.net + (pick ? ".pick" : "") + (a.heard < now() - 86400 ? ".far" : ""), { type: "button", title: nodeName(a), "aria-label": nodeName(a), "data-k": a.net + ":" + a.key,
          style: "left:" + Math.round(px) + "px;top:" + Math.round(py) + "px", onclick: function (e) { if (e.detail === 0) pickNode(a.net + ":" + a.key); } }, h("i"), free && h("span", label)));
      });
      if (S.st && S.st.pos) add(marks, h("div.mk.me", { title: T("Ty"), style: "left:" + Math.round(X(S.st.pos.lon, V.z) - ox) + "px;top:" + Math.round(Y(S.st.pos.lat, V.z) - oy) + "px" }, h("i"), h("span", T("Ty"))));
      note(l.length);
    }
    function note(count) {
      var c = count == null ? nodes().length : count;
      empty.hidden = !(c === 0 || (S.st && S.st.tiles && missed > 3 && got === 0));
      empty.textContent = c === 0 ? T("Żaden usłyszany węzeł nie podał jeszcze pozycji.") : T("Podkład mapy pobiera Twój telefon lub komputer z internetu. Teraz go nie ma, więc widać same węzły.");
    }
    function pickNode(k) {
      mapPick = k;
      var n = k && nodeBy(k.slice(0, 2), k.slice(3));
      card.hidden = !n;
      card.textContent = "";
      if (n) {
        var m = away(n);
        add(card, [h("div.sheet-head", h("div", h("b", nodeName(n)), h("p.note", [NETS[n.net], T(n.kind)].filter(Boolean).join(" · "))), iconBtn("close", T("Zamknij"), function () { pickNode(null); })),
          h("p.note", [hops(n.hops), m != null && T("{0} stąd", dist(m)), battery(n) && T("bateria: {0}", battery(n)), n.heard && T("słyszany {0}", ago(n.heard)), n.pos_err && T("dokładność ±{0}", dist(n.pos_err))].filter(Boolean).join(" · ")),
          h("div.row-b", btn(T("Szczegóły"), "info", function () { drawNode(n); }), n.can_write && btn(T("Napisz"), "chat", function () { openRoom(n.net, "dm:" + n.key); }, "primary"))]);
      }
      schedule();
    }
    box.addEventListener("pointerdown", function (e) {
      if (e.target.closest(".zoom, .map-card, .map-attr")) return;
      box.setPointerCapture(e.pointerId);
      ptr[e.pointerId] = { x: e.clientX, y: e.clientY, k: (e.target.closest(".mk") || { dataset: {} }).dataset.k };
      if (Object.keys(ptr).length === 1) moved = 0;
      pinch = 0;
    });
    box.addEventListener("pointermove", function (e) {
      var p = ptr[e.pointerId];
      if (!p) return;
      var ids = Object.keys(ptr), dx = e.clientX - p.x, dy = e.clientY - p.y;
      moved += Math.abs(dx) + Math.abs(dy);
      p.x = e.clientX; p.y = e.clientY;
      V.x -= dx / ids.length; V.y -= dy / ids.length;
      if (ids.length === 2) {
        var a = ptr[ids[0]], b = ptr[ids[1]], d = Math.hypot(a.x - b.x, a.y - b.y), r = box.getBoundingClientRect();
        if (!pinch) pinch = d;
        if (d / pinch > 1.5 || d / pinch < 0.67) { zoom(d > pinch ? 1 : -1, (a.x + b.x) / 2 - r.left, (a.y + b.y) / 2 - r.top); pinch = d; }
      }
      schedule();
    });
    function up(e) { var p = ptr[e.pointerId]; delete ptr[e.pointerId]; pinch = 0; if (p && moved < 8 && e.type === "pointerup") { if (p.k) pickNode(p.k); else if (mapPick) pickNode(null); } }
    box.addEventListener("pointerup", up);
    box.addEventListener("pointercancel", up);
    var wheel = 0;
    box.addEventListener("wheel", function (e) { e.preventDefault(); wheel += e.deltaY; if (Math.abs(wheel) > 60) { var r = box.getBoundingClientRect(); zoom(wheel < 0 ? 1 : -1, e.clientX - r.left, e.clientY - r.top); wheel = 0; } }, { passive: false });
    box.addEventListener("dblclick", function (e) { if (!e.target.closest(".zoom, .map-card")) { var r = box.getBoundingClientRect(); zoom(1, e.clientX - r.left, e.clientY - r.top); } });
    V = V || { x: X(19.2, 6), y: Y(52.1, 6), z: 6 };
    var first = !V.seen;
    function load() {
      Promise.all([loadNodes("mt"), loadNodes("mc")]).then(function () {
        if (S.view !== me) return;
        var n = mapPick && nodeBy(mapPick.slice(0, 2), mapPick.slice(3));
        if (n && n.lat != null && first) { V = { z: 13, x: X(n.lon, 13), y: Y(n.lat, 13) }; pickNode(mapPick); } else if (first) fit(); else schedule();
        if (nodes().length) { first = false; V.seen = true; }
      }).catch(function (e) { toast(e.message); });
    }
    var onsize = function () { schedule(); };
    window.addEventListener("resize", onsize);
    if (mapPick) first = true;
    var me = { netChanged: function () { seg.draw(); pickNode(null); fit(); }, state: load, refresh: function () { schedule(); }, close: function () { window.removeEventListener("resize", onsize); mapPick = null; } };
    setTimeout(function () { schedule(); load(); }, 0);
    return me;
  };

  // ---- for the curious: packets, spectrum, charts, counters

  var PORTS = { 1: T("wiadomość"), 3: T("pozycja"), 4: T("dane węzła"), 5: T("potwierdzenie"), 6: T("administracja"), 8: T("punkt na mapie"), 10: T("czujnik"), 34: T("licznik osób"), 65: T("przechowane"), 66: T("test zasięgu"), 67: T("telemetria"), 70: T("trasa"), 71: T("sąsiedzi"), 72: "ATAK", 73: T("raport mapy") };
  var MCT = [T("zapytanie"), T("odpowiedź"), T("prywatna"), T("potwierdzenie"), T("ogłoszenie"), T("kanał"), T("dane kanału"), T("anonimowa"), T("droga"), T("ślad"), T("wieloczęściowy"), T("sterowanie"), "?", "?", "?", T("własny")];
  var MCR = [T("zasięg regionu, rozsyłany"), T("rozsyłany"), T("wprost"), T("region, wprost")];
  var PKS = [T("odczytany"), T("brak klucza"), T("powtórzony"), T("uszkodzony"), T("nie do nas")];
  function packet(p) {
    var d = unhex(p.d), r = { what: "", who: "", extra: [] }, le = function (i) { return hex8(d[i] | d[i + 1] << 8 | d[i + 2] << 16 | d[i + 3] << 24); };
    if (p.st === 3) { r.what = T("uszkodzony"); return r; }
    if (p.net === "mt") {
      if (d.length < 16) return r;
      var to = le(0), from = le(4), f = nodeBy("mt", from), t = nodeBy("mt", to), hl = d[12] & 7, hs = d[12] >> 5;
      r.what = p.port >= 0 ? PORTS[p.port] || T("port {0}", p.port) : p.tx ? T("nasz pakiet") : p.st === 1 ? T("cudzy kanał") : p.st === 4 ? T("prywatna innych") : "";
      r.who = p.tx ? T("Ty") : f ? nodeName(f) : "!" + from;
      r.to = to === "ffffffff" ? T("wszyscy") : t ? nodeName(t) : "!" + to;
      r.hops = hs >= hl && hs ? hs - hl : -1;
      r.extra = [[T("Od"), "!" + from], [T("Do"), to === "ffffffff" ? T("wszyscy") : "!" + to], [T("Numer pakietu"), le(8)], [T("Przeskoki"), T("{0} na starcie, zostało {1}", hs, hl)], [T("Prosi o potwierdzenie"), d[12] & 8 ? T("tak") : T("nie")],
        [T("Przez MQTT"), d[12] & 16 ? T("tak") : T("nie")], [T("Skrót kanału"), "0x" + tohex([d[13]])], [T("Następny węzeł"), d[14] ? "…" + tohex([d[14]]) : T("dowolny")], [T("Nadał"), "…" + tohex([d[15]]) + " " + (byByte("mt", tohex([d[15]])) || "")], [T("Treść"), T("{0} B zaszyfrowane", d.length - 16)]];
    } else {
      var rt = d[0] & 3, ty = d[0] >> 2 & 15, i = rt === 0 || rt === 3 ? 5 : 1, pl = d[i] || 0, cnt = pl & 63, sz = (pl >> 6) + 1, path = [];
      for (var k = 0; k < cnt; k++) path.push(tohex(d.slice(i + 1 + k * sz, i + 1 + (k + 1) * sz)));
      var b = d.slice(i + 1 + cnt * sz);
      r.what = MCT[ty];
      r.hops = cnt;
      if (ty === 4 && b.length > 36) { var n = nodeBy("mc", hex8(b[0] | b[1] << 8 | b[2] << 16 | b[3] << 24)); r.who = n ? nodeName(n) : tohex(b.slice(0, 4)); }
      else if (ty === 0 || ty === 1 || ty === 2 || ty === 8) { r.who = tohex([b[1]]) + "…"; r.to = tohex([b[0]]) + "…"; }
      else if (ty === 5 || ty === 6) r.who = T("kanał 0x") + tohex([b[0]]);
      if (p.tx) r.who = T("Ty");
      r.extra = [[T("Rodzaj"), ty + " " + MCT[ty]], [T("Rozsyłanie"), MCR[rt]], [T("Wersja"), String(d[0] >> 6)], i === 5 && [T("Kod regionu"), tohex(d.slice(1, 5))],
        [T("Droga"), path.length ? path.map(function (x) { return x + (byByte("mc", x) ? " (" + byByte("mc", x) + ")" : ""); }).join(" → ") : T("wprost")], [T("Treść"), b.length + " B"]];
    }
    return r;
  }

  var packets = [], packetsLast = 0, packetsAsked = null;
  // Two tabs may ask at the same moment: they share the answer, or packets would be there twice.
  function morePackets() {
    return packetsAsked = packetsAsked || api("packets?since=" + packetsLast).then(function (j) {
      packetsAsked = null;
      if (j.last < packetsLast) packets = [];
      packetsLast = j.last;
      packets = packets.concat(j.packets).slice(-600);
      return j.packets.length;
    }, function (e) { packetsAsked = null; throw e; });
  }
  function ofReceiver(show) { return function (p) { return show === "all" || p.net === show || rxOfSf(p.net, p.sf) + "!" === show; }; }
  function receiverSelect(f) {
    var l = [["all", T("Obie sieci")], ["mt", NETS.mt]].concat(two() ? receivers().slice(0, 2).map(function (x) { return [x.id + "!", x.full]; }) : [], [["mc", NETS.mc]]), e = h("select.field", { "aria-label": T("Sieć") }, l.map(function (o) { return h("option", { value: o[0] }, o[1]); }));
    e.addEventListener("input", function () { f(e.value); });
    return e;
  }
  var nerdTab = stored("nerdtab") || "pakiety";
  views.nerd = function (root) {
    var tabs = [["pakiety", T("Pakiety")], ["analiza", T("Analiza")], ["widmo", T("Widmo")], ["wykresy", T("Ruch")], ["liczniki", T("Liczniki")]], seg = h("div.seg.sub"), body = h("div"), sub = null;
    add(root, [seg, body]);
    function open(id) {
      if (sub && sub.close) sub.close();
      nerdTab = id; stored("nerdtab", id);
      seg.textContent = "";
      tabs.forEach(function (t) { add(seg, h("button" + (t[0] === id ? ".on" : ""), { type: "button", onclick: function () { open(t[0]); } }, t[1])); });
      body.textContent = "";
      sub = { pakiety: packetsTab, analiza: analysisTab, widmo: spectrumTab, wykresy: chartsTab, liczniki: countersTab }[id](body);
    }
    open(tabs.some(function (t) { return t[0] === nerdTab; }) ? nerdTab : "pakiety");
    return { state: function () { if (sub.state) sub.state(); }, close: function () { if (sub.close) sub.close(); }, refresh: quiet };
  };

  function packetsTab(root) {
    var show = "all", find = "", hold = false, openSeq = 0, tb = h("tbody"), hint = h("p.note", { style: "margin:0 4px 10px" });
    var sel = receiverSelect(function (v) { show = v; draw(); });
    var text0 = h("input.field", { type: "search", placeholder: T("Szukaj: nadawca, rodzaj"), "aria-label": T("Szukaj: nadawca, rodzaj"), oninput: function () { find = this.value.trim().toLowerCase(); draw(); } });
    var pause = btn(T("Zatrzymaj"), null, function () { hold = !hold; pause.lastChild.textContent = hold ? T("Wznów") : T("Zatrzymaj"); if (!hold) load(); });
    add(root, [h("div.nodes-head", sel, text0, pause, btn(T("Zapisz"), "download", function () { save("multimesh-pakiety.json", JSON.stringify(packets, null, 1)); })), hint,
      h("div.card.pk-wrap", h("table.pk", h("thead", h("tr", [T("Czas"), T("Sieć"), T("Co"), T("Od"), T("Do"), T("Skoki"), "SNR", "RSSI", T("Odch."), "B", "ms"].map(function (t, i) { return h(i > 4 ? "th.num" : "th", t); }))), tb))]);
    function draw() {
      var l = packets.filter(ofReceiver(show)).filter(function (p) { if (!find) return true; var r = packet(p); return (r.what + " " + r.who + " " + (r.to || "")).toLowerCase().indexOf(find) >= 0; });
      hint.textContent = T("Każdy pakiet, który radio zdekodowało, najnowsze u góry. Dotknij wiersza, żeby zobaczyć całość. Widać {0}.", l.length);
      tb.textContent = "";
      l.slice(-200).reverse().forEach(function (p) {
        var r = packet(p);
        add(tb, h("tr.p", { onclick: function () { openSeq = openSeq === p.seq ? 0 : p.seq; draw(); } }, h("td", p.t ? hm(p.t) + ":" + pad(new Date(p.t * 1000).getSeconds()) : "+" + Math.round(p.up / 1000) + " s"),
          h("td", h("i.key." + (p.tx ? "tx" : rxOfSf(p.net, p.sf))), p.tx ? T("nadany") : p.net === "mt" && two() ? nameOfSf(p.sf) : NETS[p.net]), h("td", p.st === 2 ? (r.what ? r.what + ", " : "") + T("powtórzony") : r.what), h("td", r.who), h("td", r.to || ""), h("td.num", r.hops >= 0 ? r.hops : ""),
          h("td.num", p.tx ? "" : fix(p.snr, 1)), h("td.num", p.tx ? "" : p.rssi), h("td.num", p.tx ? "" : fix(p.cfo, 0)), h("td.num", p.d.length / 2), h("td.num", p.air)));
        if (p.seq === openSeq) add(tb, h("tr", h("td.x", { colspan: 11 }, facts([[T("Stan"), p.tx ? T("nadany przez nas") : PKS[p.st]], [T("Modulacja"), "SF" + p.sf + (p.net === "mt" ? ", " + nameOfSf(p.sf) : "") + ", 4/" + (p.cr + 4)], !p.tx && [T("Preambuła"), T("{0} symboli", p.pre)]].concat(r.extra)), h("span.raw", p.d.replace(/(..)/g, "$1 ").trim()))));
      });
      if (!l.length) add(tb, h("tr", h("td.x", { colspan: 11 }, T("Czekam na pierwszy pakiet…"))));
    }
    function load() {
      if (hold) return;
      morePackets().then(function (n) { if (n) draw(); }).catch(quiet);
    }
    Promise.all([loadNodes("mt"), loadNodes("mc")]).then(draw, draw);
    draw(); load();
    return { state: load };
  }

  // One measure by name, the largest first.
  function bars1(list, fmt) {
    var top = Math.max.apply(null, list.map(function (x) { return x[1]; }).concat(0.0001));
    return h("div.rows", list.length ? list.map(function (x) { return h("div.r", h("div", h("span", x[0]), h("b", fmt(x))), h("div.m-bar", h("i", { style: "width:" + x[1] / top * 100 + "%" }))); }) : h("p.note", T("Czekam na pierwszy pakiet…")));
  }
  function analysisTab(root) {
    var show = "all", sel = receiverSelect(function (v) { show = v; draw(); }), hint = h("p.note", { style: "margin:0 4px 10px" }), types = h("div"), who = h("div"), ways = h("div"), sig = h("div");
    function card(t, note, body) { return h("section.card.set", h("h2", t), body, h("p.note", note)); }
    // How long a text is on the air, with each profile.
    var len = h("input", { type: "range", min: 1, max: 200, value: 40, "aria-label": T("Długość tekstu") }), calc = h("div"), lenText = h("b");
    function reckon() {
      var n = +len.value, lim = S.st && S.st.air_limit / 1000 || 324;
      lenText.textContent = T("{0} B tekstu", n);
      calc.textContent = "";
      add(calc, bars1(Object.keys(SF).map(function (k) { return [k + ", SF" + SF[k], textAir("mt", SF[k], n), SNR_MIN[SF[k]]]; }).concat([[NETS.mc + ", SF8", textAir("mc", 8, Math.min(n, 150)), SNR_MIN[8]]]), function (x) { return T("{0} s · {1} na godzinę · od {2} dB", fix(x[1], 2), num(Math.floor(lim / x[1])), fix(x[2], 1)); }));
    }
    len.addEventListener("input", reckon);
    add(root, [h("div.nodes-head", sel, btn(T("Zapisz raport"), "download", report)), hint, h("div.cols",
      card(T("Rodzaje pakietów"), T("Udział w czasie zajętego eteru."), types), card(T("Kto nadaje najwięcej"), T("Czas w eterze z powtórzeniami przez inne węzły, o ile było je słychać."), who),
      card(T("Przeskoki"), T("Przez ile węzłów przeszły pakiety, zanim tu dotarły."), ways), card(T("Zapas sygnału"), T("O ile dB pakiety były powyżej granicy odbioru swojego profilu."), sig),
      card(T("Kalkulator czasu nadawania"), T("Im wolniejszy profil, tym słabszy sygnał da się odebrać, ale wiadomość dłużej zajmuje eter. Liczba na godzinę to Twój limit."), h("div.set", h("label.f", lenText, len), calc)))]);
    function sumBy(l, key, val) { var o = {}; l.forEach(function (p) { var k = key(p); if (k) o[k] = (o[k] || 0) + val(p); }); return Object.keys(o).map(function (k) { return [k, o[k]]; }).sort(function (a, b) { return b[1] - a[1]; }); }
    function draw() {
      var l = packets.filter(ofReceiver(show)).filter(function (p) { return !p.tx; }), good = l.filter(function (p) { return p.st !== 3; }).map(function (p) { var r = packet(p); return { p: p, r: r }; }), air = l.reduce(function (a, p) { return a + p.air; }, 0) || 1;
      var t0 = l.length && l[0].t, span0 = t0 ? now() - t0 : 0;
      hint.textContent = T("Z pakietów, które ma ta strona: {0}.", l.length) + (span0 > 60 ? " " + T("Najstarszy sprzed {0}.", span(span0)) : "");
      var put = function (e, x) { e.textContent = ""; add(e, x); }, one = function () { return 1; };
      put(types, bars1(sumBy(l, function (p) { return packet(p).what || T("pakiet"); }, function (p) { return p.air; }).slice(0, 10), function (x) { return fix(x[1] / air * 100, 0) + "%"; }));
      var count = {}; good.forEach(function (x) { count[x.r.who] = (count[x.r.who] || 0) + 1; });
      put(who, bars1(sumBy(good, function (x) { return x.r.who; }, function (x) { return x.p.air; }).slice(0, 10), function (x) { return fix(x[1] / 1000, 1) + " s · " + plural(count[x[0]], "pakiet|pakiety|pakietów"); }));
      put(ways, bars1(sumBy(good.filter(function (x) { return x.r.hops >= 0; }), function (x) { return x.r.hops > 6 ? "7+" : String(x.r.hops); }, one).sort(function (a, b) { return parseInt(a[0], 10) - parseInt(b[0], 10); }).map(function (x) { return [x[0] === "7+" ? "7+" : hops(+x[0]), x[1]]; }), function (x) { return num(x[1]); }));
      var m = good.map(function (x) { return x.p.snr - (SNR_MIN[x.p.sf] || -10); }), part = function (lo, hi) { return m.filter(function (v) { return v >= lo && v < hi; }).length; };
      put(sig, bars1(m.length ? [[T("bardzo dobry") + ", 15+ dB", part(15, 99)], [T("dobry") + ", 8–15 dB", part(8, 15)], [T("słaby") + ", 3–8 dB", part(3, 8)], [T("na granicy odbioru"), part(-99, 3)]] : [], function (x) { return num(x[1]); }));
    }
    // Only counters: no names, keys, addresses or texts.
    function report() {
      api("stats").then(function (j) { delete j.wifi; delete j.store.oldest; save("multimesh-raport.json", JSON.stringify({ profiles: profiles().map(function (p) { return p.name; }), stats: j }, null, 1)); }).catch(function (e) { toast(e.message); });
    }
    function load() { morePackets().then(function (n) { if (n) draw(); }).catch(quiet); }
    Promise.all([loadNodes("mt"), loadNodes("mc")]).then(draw, draw);
    reckon(); draw(); load();
    return { state: load };
  }

  function css(v) { return getComputedStyle(document.documentElement).getPropertyValue(v).trim(); }
  function canvas(c, hgt) {
    var r = window.devicePixelRatio || 1, w = c.clientWidth || 300;
    if (c.width !== Math.round(w * r) || c.height !== Math.round(hgt * r)) { c.width = Math.round(w * r); c.height = Math.round(hgt * r); c.style.height = hgt + "px"; }
    var g = c.getContext("2d");
    g.setTransform(r, 0, 0, r, 0, 0);
    g.font = "500 11px Montserrat, system-ui, sans-serif";
    return { g: g, w: w, h: hgt };
  }

  function spectrumTab(root) {
    var line = h("canvas", { role: "img", "aria-label": T("Widmo pasma") }), fall = h("canvas", { "aria-hidden": "true" }), on = true, timer = 0, base = null, hover = -1, last = null, tip = h("div.tip", { hidden: true });
    var pause = btn(T("Zatrzymaj"), null, function () { on = !on; pause.lastChild.textContent = on ? T("Zatrzymaj") : T("Wznów"); if (on) load(); });
    var P = { l: 34, r: 8, t: 24, b: 20 };
    add(root, h("div.card.chart", h("div.sheet-head", h("h3", T("Pasmo 869,275–869,775 MHz na żywo")), pause), line, fall, tip,
      h("div.lg", h("span", T("Linia: średni poziom. Wypełnienie: najwyższy w ćwierć sekundy.")), h("span", h("i.key.mt"), T("kanał Meshtastic")), h("span", h("i.key.mc"), T("kanał MeshCore"))),
      h("p.note", T("Poziom w dB względem szumu tła. Niżej te same dane w czasie, najnowsze u góry: im jaśniej, tym silniejszy sygnał."))));
    function draw() {
      if (!last) return;
      var c = canvas(line, 240), g = c.g, n = last.mean.length, w = c.w - P.l - P.r, t = c.h - P.t - P.b, top = 45;
      var x = function (i) { return P.l + i * w / (n - 1); }, y = function (v) { return P.t + t * (1 - Math.max(-3, Math.min(top, v)) / top); }, fx = function (f) { return P.l + (f - last.centre + last.span / 2) / last.span * w; };
      g.clearRect(0, 0, c.w, c.h);
      [["mt", 869400000, 869650000, 0], ["mc", 869586750, 869649250, 12]].forEach(function (b) {
        g.fillStyle = css("--" + b[0]); g.globalAlpha = 0.1; g.fillRect(fx(b[1]), P.t, fx(b[2]) - fx(b[1]), t); g.globalAlpha = 1; g.fillRect(fx(b[1]), P.t - 4 - b[3] / 2, fx(b[2]) - fx(b[1]), 3);
      });
      g.strokeStyle = css("--grid"); g.fillStyle = css("--dim"); g.lineWidth = 1; g.textAlign = "right";
      for (var v = 0; v <= 40; v += 10) { g.beginPath(); g.moveTo(P.l, y(v) + 0.5); g.lineTo(c.w - P.r, y(v) + 0.5); g.stroke(); g.fillText(v, P.l - 6, y(v) + 4); }
      g.textAlign = "center";
      for (var f = 869300000; f < 869775000; f += c.w < 500 ? 200000 : 100000) g.fillText(fix(f / 1e6, 1), fx(f), c.h - 5);
      var path = function (a) { g.beginPath(); a.forEach(function (v, i) { g[i ? "lineTo" : "moveTo"](x(i), y(v - base)); }); };
      path(last.top); g.lineTo(x(n - 1), y(0)); g.lineTo(x(0), y(0)); g.closePath(); g.fillStyle = css("--text"); g.globalAlpha = 0.13; g.fill(); g.globalAlpha = 1;
      path(last.mean); g.strokeStyle = css("--text"); g.lineWidth = 2; g.lineJoin = "round"; g.stroke();
      if (hover >= 0) {
        g.strokeStyle = css("--dim"); g.lineWidth = 1; g.beginPath(); g.moveTo(x(hover), P.t); g.lineTo(x(hover), P.t + t); g.stroke();
        tip.textContent = ""; add(tip, [fix((last.centre - last.span / 2 + hover * last.span / (n - 1)) / 1e6, 3) + " MHz", h("br"), T("średnio {0} dB", fix(last.mean[hover] - base, 1)), h("br"), T("najwyżej {0} dB", fix(last.top[hover] - base, 1))]);
      }
    }
    function scroll() {
      var r = window.devicePixelRatio || 1, w = Math.max(64, Math.round(((fall.clientWidth || 300) - P.l - P.r))), H = 180;
      if (fall.width !== w) { fall.width = w; fall.height = H; fall.style.cssText = "width:calc(100% - " + (P.l + P.r) + "px);margin-left:" + P.l + "px;height:" + H + "px;border-radius:8px;background:#0B0D10"; }
      var g = fall.getContext("2d"), d = g.createImageData(w, 2), n = last.mean.length;
      g.drawImage(fall, 0, 2);
      // One hue from the dark of the page to almost white: level only.
      for (var i = 0; i < w; i++) {
        var v = Math.max(0, Math.min(1, (last.top[Math.floor(i * n / w)] - base - 4) / 34)), c = v < 0.5 ? [11 + v * 2 * 221, 13 + v * 2 * 87, 16 - v * 2 * 6] : [232 + (v - 0.5) * 46, 100 + (v - 0.5) * 300, 10 + (v - 0.5) * 420];
        for (var k = 0; k < 2; k++) { var o = (k * w + i) * 4; d.data[o] = c[0]; d.data[o + 1] = c[1]; d.data[o + 2] = c[2]; d.data[o + 3] = 255; }
      }
      g.putImageData(d, 0, 0);
    }
    function load() {
      clearTimeout(timer);
      if (!on || !document.contains(line)) return;
      api("spectrum").then(function (j) {
        if (!j.mean.length) return;
        var floor = j.mean.slice().sort(function (a, b) { return a - b; })[Math.floor(j.mean.length * 0.3)];
        base = base == null ? floor : base + (floor - base) * 0.1;
        last = j; draw(); scroll();
      }).catch(quiet).then(function () { timer = setTimeout(load, document.hidden ? 3000 : 350); });
    }
    line.addEventListener("pointermove", function (e) {
      if (!last) return;
      var b = line.getBoundingClientRect(), n = last.mean.length;
      hover = Math.max(0, Math.min(n - 1, Math.round((e.clientX - b.left - P.l) / (b.width - P.l - P.r) * (n - 1))));
      tip.hidden = false; draw();
      tip.style.left = Math.min(b.width - 130, Math.max(0, e.clientX - b.left + 14)) + "px"; tip.style.top = line.offsetTop + 30 + "px";
    });
    line.addEventListener("pointerleave", function () { hover = -1; tip.hidden = true; draw(); });
    setTimeout(load, 0);
    return { close: function () { on = false; clearTimeout(timer); } };
  }

  // Columns, one or more series on top of one another; a shared look for the day's charts.
  function chart(title, note, series, fmt, opts) {
    var c = h("canvas", { role: "img", "aria-label": title }), tip = h("div.tip", { hidden: true }), data = [], hover = -1, P = { l: 40, r: 6, t: 8, b: 20 }, line = opts && opts.line;
    var box = h("div.card.chart", h("h3", title), series.length > 1 && h("div.lg", series.map(function (s) { return h("span", h("i.key." + s.key), s.name); })), c, tip, h("p.note", note));
    var N = 144, ends = 0, step = 600;
    function nice(m) { var p = Math.pow(10, Math.floor(Math.log10(m))), k = m / p; return (k <= 1 ? 1 : k <= 2 ? 2 : k <= 5 ? 5 : 10) * p; }
    function draw() {
      var s = canvas(c, 170), g = s.g, w = s.w - P.l - P.r, t = s.h - P.t - P.b, lo = 0, hi = 0;
      data.forEach(function (d) { if (line) { if (d[0] == null) return; lo = Math.min(lo || d[0], d[0]); hi = hi ? Math.max(hi, d[0]) : d[0]; } else hi = Math.max(hi, d.reduce(function (a, b) { return a + b; }, 0)); });
      if (line) { lo = Math.floor((lo - 3) / 5) * 5; hi = Math.ceil((hi + 3) / 5) * 5; } else hi = nice(hi || 1);
      var bw = w / N, x = function (i) { return P.l + (N - data.length + i) * bw; }, y = function (v) { return P.t + t * (1 - (v - lo) / (hi - lo || 1)); };
      g.clearRect(0, 0, s.w, s.h);
      g.strokeStyle = css("--grid"); g.fillStyle = css("--dim"); g.textAlign = "right"; g.lineWidth = 1;
      for (var k = 0; k <= 2; k++) { var v = lo + (hi - lo) * k / 2; g.beginPath(); g.moveTo(P.l, Math.round(y(v)) + 0.5); g.lineTo(s.w - P.r, Math.round(y(v)) + 0.5); g.stroke(); g.fillText(fmt(v, true), P.l - 6, y(v) + 4); }
      g.textAlign = "center";
      for (var q = 0; q <= 4; q++) { var at = ends - (4 - q) * 6 * 3600; g.textAlign = q === 0 ? "left" : q === 4 ? "right" : "center"; g.fillText(q === 4 ? T("teraz") : hm(at), P.l + w * q / 4, s.h - 5); }
      if (line) {
        g.strokeStyle = css("--" + series[0].key); g.lineWidth = 2; g.lineJoin = "round"; g.beginPath();
        var pen = false;
        data.forEach(function (d, i) { if (d[0] == null) { pen = false; return; } g[pen ? "lineTo" : "moveTo"](x(i) + bw / 2, y(d[0])); pen = true; });
        g.stroke();
        var z = data.length - 1; if (z >= 0 && data[z][0] != null) { g.fillStyle = css("--" + series[0].key); g.beginPath(); g.arc(x(z) + bw / 2, y(data[z][0]), 4, 0, 7); g.fill(); }
      } else data.forEach(function (d, i) {
        var b = 0, wide = Math.max(1, bw - (bw > 4 ? 2 : 0.6));
        d.forEach(function (v, n) { if (!v) return; var y1 = y(b + v), y0 = y(b); g.fillStyle = css("--" + series[n].key); g.globalAlpha = hover < 0 || hover === i ? 1 : 0.45; g.fillRect(x(i), y1, wide, Math.max(1, y0 - y1 - (b ? 1 : 0))); b += v; });
        g.globalAlpha = 1;
      });
    }
    c.addEventListener("pointermove", function (e) {
      var b = c.getBoundingClientRect(), i = Math.floor((e.clientX - b.left - P.l) / ((b.width - P.l - P.r) / N)) - (N - data.length);
      hover = i >= 0 && i < data.length ? i : -1;
      tip.hidden = hover < 0;
      if (hover >= 0) {
        var t1 = ends - (data.length - 1 - hover) * step;
        tip.textContent = "";
        add(tip, [h("b", hm(t1 - step) + "–" + hm(t1)), series.map(function (s, n) { return [h("br"), series.length > 1 && h("i.key." + s.key), s.name + ": " + (data[hover][n] == null ? T("brak") : fmt(data[hover][n]))]; })]);
        tip.style.left = Math.min(b.width - 170, Math.max(0, e.clientX - b.left + 12)) + "px"; tip.style.top = c.offsetTop + 6 + "px";
      }
      draw();
    });
    c.addEventListener("pointerleave", function () { hover = -1; tip.hidden = true; draw(); });
    return { el: box, set: function (d, st) { data = d; step = st; ends = now(); draw(); }, draw: draw };
  }
  function chartsTab(root) {
    var both = two(), rx = receivers().map(function (x) { return { name: x.full, key: x.id }; });
    var a = chart(T("Odebrane pakiety"), T("Liczba poprawnych pakietów na 10 minut, ostatnia doba."), rx, function (v) { return num(Math.round(v)); });
    var b = chart(T("Zajętość eteru"), T("Jaką część czasu zajmowały pakiety, które urządzenie usłyszało lub nadało."), rx.concat([{ name: T("Nasze nadawanie"), key: "tx" }]), function (v) { return fix(v, v < 10 ? 1 : 0) + "%"; });
    var e = chart(T("Szum tła"), T("Najniższy poziom sygnału w każdych 10 minutach, w dBm. Im niżej, tym lepiej słychać słabe węzły."), [{ name: T("Szum"), key: "mt" }], function (v, axis) { return fix(v, axis ? 0 : 1) + (axis ? "" : " dBm"); }, { line: true });
    var tiles = h("div.tiles"), n = 0;
    add(root, [tiles, h("div.cols", a.el, b.el, e.el)]);
    function load() {
      api("stats").then(function (j) {
        var H = j.hist, sum = function (k) { return H.good.reduce(function (s, x) { return s + x[k]; }, 0); };
        a.set(H.good.map(function (x) { return both ? [x[0], x[2], x[1]] : [x[0] + x[2], x[1]]; }), H.step);
        b.set(H.air.map(function (x) { return both ? [x[0], x[3], x[1], x[2]] : [x[0] + x[3], x[1], x[2]]; }).map(function (x, i) { var ms = (i === H.air.length - 1 ? Math.max(30, H.now) : H.step) * 10; return x.map(function (v) { return Math.min(100, v / ms); }); }), H.step);
        e.set(H.noise.map(function (v) { return [v || null]; }), H.step);
        tiles.textContent = "";
        add(tiles, receivers().map(function (x) { var k = { mt: 0, mc: 1, mt2: 2 }[x.id]; return [x.full, num(sum(k)), T("pakietów, {0} w godzinę", plural(j.nets[k] ? j.nets[k].senders : 0, "nadawca|nadawców|nadawców"))]; }).concat([
          [T("Nasze nadawanie"), fix(j.air.used / 1000, 1) + " s", T("z {0} s w tej godzinie", j.air.limit / 1000)], [T("Naraz z obu sieci"), num(j.radio.mixed), T("nakładających się par")]]).map(function (t) { return h("div.tile", h("span", t[0]), h("b", t[1]), h("small", t[2])); }));
      }).catch(quiet);
    }
    var re = function () { a.draw(); b.draw(); e.draw(); };
    window.addEventListener("resize", re);
    load();
    return { state: function () { if (++n % 5 === 0) load(); }, close: function () { window.removeEventListener("resize", re); } };
  }
  function countersTab(root) {
    var box = h("div.cols"), n = 0;
    add(root, box);
    function card(t, rows) { return h("section.card.set", h("h2", t), facts(rows)); }
    function cpuCard(s) {
      var P = profiles(), slow = P.length > 1 ? P.slice().sort(function (a, b) { return b.sf - a.sf; })[0] : P[0] && P[0].sf >= 10 ? P[0] : null, fast = P.filter(function (p) { return p !== slow; })[0];
      var label = { mesh_radio: T("Odczyt radia"), modem_mt: fast ? T("Filtr i dekoder {0}", fast.name) : T("Filtr Meshtastic"), modem_mt2: slow ? T("Dekoder {0}", slow.name) : "", modem_mc: T("Dekoder MeshCore"), mesh_svc: T("Wiadomości i szyfrowanie") };
      return h("section.card.set", h("h2", T("Procesor")), [1, 0].map(function (c) {
        var l = s.tasks.filter(function (t) { return t.core === c && label[t.id]; }), rest = Math.max(0, s.cpu[c] - l.reduce(function (a, t) { return a + t.part; }, 0));
        return h("div.set", meter(T("Rdzeń {0}", c), fix(s.cpu[c] * 100, 0) + "%", s.cpu[c], { level: s.cpu[c] < 0.85 ? "ok" : s.cpu[c] < 0.95 ? "warn" : "bad" }), facts(l.map(function (t) { return [label[t.id], fix(t.part * 100, 0) + "%"]; }).concat([[c ? T("Reszta") : T("Wi-Fi, strona i reszta"), fix(rest * 100, 0) + "%"]])));
      }));
    }
    function load() {
      api("stats").then(function (j) {
        var r = j.radio, s = j.sys, d = j.store, m = r.minute, lost = m.tx + m.fifo + m.spi + m.other;
        box.textContent = "";
        add(box, j.nets.slice().sort(function (a, b) { return (a.id === "mc") - (b.id === "mc"); }).map(function (x) {
          return card((receivers().filter(function (y) { return y.id === x.id; })[0] || { full: NETS.mt }).full, [!x.ok && [T("Stan"), T("nie odbiera")], [T("Częstotliwość"), fix(x.freq / 1e6, 3) + " MHz"], [T("Modulacja"), "SF" + x.sf + ", " + fix(x.bw / 1000, 1) + " kHz, 4/" + x.cr], [T("Preambuła, słowo sieci"), T("{0} symboli", x.pre) + ", 0x" + x.sync.toString(16)], [T("Moc nadawania"), x.dbm + " dBm"],
            [T("Pakiety dobre / uszkodzone"), num(x.good) + " / " + num(x.bad)], [T("Odczytane / bez klucza"), num(x.readable) + " / " + num(x.no_key)], x.id !== "mt2" && [T("Nadane"), num(x.sent)], [T("Podejrzenia preambuły"), num(x.candidates)], [T("Synchronizacje / nagłówki"), num(x.syncs) + " / " + num(x.headers)],
            [T("Odchylenie nośnej"), fix(x.cfo, 0) + " Hz (" + fix(x.cfo_min, 0) + "…" + fix(x.cfo_max, 0) + ")"], [T("Obciążenie rdzenia"), fix(x.load * 100, 0) + "%"], [T("Opóźnienie teraz / najwyższe"), x.lag + " / " + x.lag_max + " ms"], [T("Odrzucone z braku miejsca"), num(x.dropped)]]);
        }), card("Radio LR2021", [[T("Stan"), r.ok ? T("odbiera") : r.error ? T(r.error) : T("nie odbiera")], [T("Oprogramowanie układu"), r.rom], ["SPI", r.spi / 1e6 + " MHz"], [T("Poziom na antenie"), T("{0} dBm, wzmocnienie {1}", fix(r.rssi, 1), r.gain)], [T("Poprawka kwarcu"), fix(r.ppb / 1000, 1) + " ppm"],
          [T("Bufor radia, najwyżej"), T("{0} z {1}", r.fifo, "1024 B")], [T("Najdłuższa przerwa odczytu"), num(r.gap_us) + " µs"], [T("Wznowienia odbioru"), num(r.restarts)], [T("Utraty próbek / błędy SPI"), r.losses + " / " + r.bus], [T("Bez odbioru w ostatniej minucie"), num(lost) + " ms" + (m.tx ? ", " + T("z tego nadawanie {0}", num(m.tx)) : "")], [T("Próbki pominięte"), num(r.skipped) + " ms"], [T("Pakiety naraz (także z obu sieci)"), r.pairs + " (" + r.mixed + ")"]]),
          cpuCard(s), card(T("Pamięć wiadomości"), [[T("Wiadomości"), num(d.messages)], [T("Zajęte"), T("{0} z {1}", d.fill + "%", size(d.bytes))], [T("Najstarsza"), d.oldest ? full(d.oldest) : ""], [T("Dziennik węzłów"), d.node_fill + "%"], [T("Kasowania sektorów"), num(d.erases)], [T("Nieudane zapisy"), String(d.failed)], [T("Utracone wiadomości"), String(d.lost)]]),
          card(T("Urządzenie"), [[T("Temperatura układu"), fix(s.temp, 0) + " °C"], [T("Czas pracy"), span(s.up)], [T("Ostatni start"), T(s.reset)], [T("Szybka pamięć wolna"), T("{0} (najmniej {1})", size(s.ram), size(s.ram_min))], [T("Największy blok"), size(s.ram_block)], [T("PSRAM wolna"), T("{0} (najmniej {1})", size(s.psram), size(s.psram_min))],
            [T("Program"), T("{0} z {1}", s.version, s.built)], ["ESP-IDF", s.idf], [T("Kopia programu"), s.slot], ["Wi-Fi", T("kanał {0}", j.wifi.ch) + (j.wifi.rssi ? ", " + j.wifi.rssi + " dBm" : "") + ", " + T("gości: {0}", j.wifi.clients)]]));
      }).catch(quiet);
    }
    load();
    return { state: function () { if (++n % 2 === 0) load(); } };
  }

  // ---------------------------------------------------------------- settings

  var LANGS = [["pl", "Polski"], ["en", "English"], ["de", "Deutsch"], ["el", "Ελληνικά"], ["es", "Español"], ["fr", "Français"], ["it", "Italiano"], ["nl", "Nederlands"], ["ru", "Русский"]];
  // Countries whose rules let anyone use 869.4-869.65 MHz like this; elsewhere the device only listens.
  var LANDS = [["PL", T("Polska")], ["AT", T("Austria")], ["BE", T("Belgia")], ["BG", T("Bułgaria")], ["HR", T("Chorwacja")], ["CY", T("Cypr")], ["CZ", T("Czechy")], ["DK", T("Dania")], ["EE", T("Estonia")], ["FI", T("Finlandia")], ["FR", T("Francja")], ["GR", T("Grecja")], ["ES", T("Hiszpania")], ["NL", T("Holandia")], ["IE", T("Irlandia")], ["IS", T("Islandia")], ["LI", T("Liechtenstein")], ["LT", T("Litwa")], ["LU", T("Luksemburg")], ["LV", T("Łotwa")], ["MT", T("Malta")], ["DE", T("Niemcy")], ["NO", T("Norwegia")], ["PT", T("Portugalia")], ["RO", T("Rumunia")], ["SK", T("Słowacja")], ["SI", T("Słowenia")], ["CH", T("Szwajcaria")], ["SE", T("Szwecja")], ["HU", T("Węgry")], ["GB", T("Wielka Brytania")], ["IT", T("Włochy")], ["", T("Inny kraj: sam odbiór")]];
  function opts(l, v) { return l.map(function (o) { return h("option", { value: o[0], selected: String(o[0]) === String(v) }, o[1]); }); }
  function field(label, input, note) { return h("label.f", h("span", label), input, note && h("small", note)); }
  function toggle(label, note, on, f) { var i = h("input", { type: "checkbox", role: "switch", checked: on, onchange: function () { f(i.checked, i); } }); return h("label.sw", h("span.t", h("b", label), note && h("small", note)), i); }
  function text(v, max, more) { return h("input.field", Object.assign({ value: v || "", maxlength: max, autocomplete: "off", autocapitalize: "off", spellcheck: "false" }, more || {})); }
  function shortOf(name) { var w = name.trim().split(/\s+/), s = w.length > 1 ? w.map(function (x) { return x[0]; }).join("") : name.trim(); while (bytes(s) > 4) s = s.slice(0, -1); return s; }
  function wifiList(pick) {
    var box = h("div.wifi-list"), cur = "";
    function load() {
      box.textContent = "";
      add(box, h("p.note", T("Szukam sieci…")));
      api("scan").then(function (j) {
        box.textContent = "";
        j.nets.forEach(function (n) { add(box, h("button" + (n.ssid === cur ? ".on" : ""), { type: "button", onclick: function () { cur = n.ssid; box.querySelectorAll("button").forEach(function (b) { b.classList.remove("on"); }); this.classList.add("on"); pick(n); } }, icon(n.rssi > -60 ? "wifi_3" : n.rssi > -75 ? "wifi_2" : "wifi_1"), h("span", n.ssid), !n.open && icon("lock"))); });
        if (!j.nets.length) add(box, h("p.note", T("Nie widać żadnej sieci 2,4 GHz.")));
      }).catch(function (e) { box.textContent = ""; add(box, [h("p.note.bad", e.message), btn(T("Szukaj ponownie"), "refresh", load)]); });
    }
    load();
    box.reload = load;
    return box;
  }
  // After new Wi-Fi settings: tells how it went, as long as this phone still reaches the device.
  function wifiWatch(box, ssid, ok) {
    var n = 0;
    (function look() {
      api("state").then(function (st) {
        var w = st.wifi;
        S.st = S.st || st;
        box.textContent = "";
        if (w.sta === "up") { add(box, [h("p", T("Połączono z siecią {0}.", ssid)), addresses(st)]); if (ok) ok(st); return; }
        if (w.sta === "failed") { add(box, h("p.note.bad", T(w.error || T("Nie udało się połączyć.")))); if (ok) ok(null); return; }
        add(box, h("p.note", T("Łączę z siecią {0}…", ssid)));
        if (++n < 40) setTimeout(look, 1500);
      }).catch(function () { if (++n < 40) setTimeout(look, 2000); });
    })();
  }
  function addresses(st) {
    return h("div.addr", h("span", T("Po przełączeniu telefonu lub komputera na tę samą sieć otwórz:")), h("b", "http://" + st.host + ".local"), st.wifi.ip && h("span", T("albo, gdy to nie zadziała, {0}", "http://" + st.wifi.ip)));
  }

  views.ustawienia = function (root) {
    var C = null, box = h("div.cols");
    add(root, box);
    function dev(b, ok) { return act("cfg/dev", b, ok || T("Zapisano")).then(load).catch(load); }
    function net(id, b, ok) { return act("cfg/net", Object.assign({ net: id }, b), ok || T("Zapisano")).then(load).catch(load); }
    function card(ic, title) { return h("section.card.set", h("h2", icon(ic), title), Array.prototype.slice.call(arguments, 2)); }
    function load() { return api("cfg").then(function (j) { C = j; if (S.view && S.view.name === "ustawienia") draw(); }).catch(function (e) { box.textContent = ""; add(box, h("p.mesh-empty", e.message)); }); }
    function draw() {
      var N = nerd(), d = C.dev, mt = C.nets[0], mc = C.nets[1], st = S.st, y = window.scrollY;
      box.textContent = "";
      add(box, [modeCard(N), meCard(N, d, mt, mc), posCard(d, mc, st), wifiCard(N, d, st), chanCard(mt, mc), radioCard(N, d, mt, mc), pageCard(N, d), deviceCard(N, d, st), aboutCard(st)]);
      window.scrollTo(0, y);
    }
    function modeCard(N) {
      var b = function (on, t, s) { return h("button" + (N === on ? ".on" : ""), { type: "button", "aria-pressed": String(N === on), onclick: function () { stored("nerd", on ? "1" : "0"); api("cfg/dev", { nerd: on }).catch(quiet); frame(); draw(); } }, h("b", t), h("small", s)); };
      return card("sliders", T("Tryb"), h("div.mode", b(false, T("Standard"), T("To, czego trzeba do rozmów.")), b(true, "Nerd", T("Wszystko, co wiadomo: pakiety, widmo, liczniki, klucze."))));
    }
    function meCard(N, d, mt, mc) {
      var a = text(mt.name, 33), s = text(mt.short, 4), b = text(mc.name, 24);
      return card("user", T("Ty w sieciach"), field(T("Nazwa w Meshtastic"), a), field(T("Skrót, do 4 znaków"), s), field(T("Nazwa w MeshCore"), b),
        btn(T("Zapisz nazwy"), "check", function () { act("cfg/net", { net: "mt", name: a.value.trim(), short: s.value.trim() }).then(function () { return act("cfg/net", { net: "mc", name: b.value.trim() }, T("Zapisano")); }).then(load).catch(quiet); }, "primary"),
        h("p.note", T("Twój adres: Meshtastic {0}, MeshCore {1}.", mt.me, mc.me)),
        h("div.btns", btn(T("Ogłoś się w Meshtastic"), "megaphone", function () { act("announce", { net: "mt" }, T("Ogłoszono w Meshtastic")).catch(quiet); }), btn(T("Ogłoś się w MeshCore"), "megaphone", function () { act("announce", { net: "mc" }, T("Ogłoszono w MeshCore")).catch(quiet); })),
        h("p.note", T("Inni napiszą do Ciebie prywatnie dopiero, gdy usłyszą Twoje ogłoszenie: jest w nim nazwa i klucz publiczny.")));
    }
    function posCard(d, mc, st) {
      var lat = text(d.lat != null ? String(d.lat) : "", 12, { inputmode: "decimal", placeholder: "52,40640" }), lon = text(d.lon != null ? String(d.lon) : "", 12, { inputmode: "decimal", placeholder: "16,92520" });
      var val = function (i) { return parseFloat(i.value.replace(",", ".")); }, p = st.pos, here = Gps.on();
      var at = p ? fix(p.lat, 5) + (LANG === "en" ? ", " : "; ") + fix(p.lon, 5) : "";
      var line = !p ? T("Położenie nie jest ustawione.") : !d.gps ? T("Wpisane ręcznie: {0}.", at) : p.age < 0 ? T("Z telefonu, sprzed ostatniego uruchomienia: {0}.", at) : T("Z telefonu, {0}: {1}.", ago(now() - p.age), at + (p.acc ? " (±" + dist(Math.max(10, p.acc)) + ")" : ""));
      return card("pin", T("Położenie"), h("p.note", line), here && Gps.error && h("p.note.bad", Gps.error),
        here ? btn(T("Wyłącz GPS tego telefonu"), "close", function () { Gps.stop(); dev({ gps: false }, T("GPS wyłączony")); }) : btn(T("Użyj GPS tego telefonu"), "locate", Gps.ask, "primary"),
        h("p.note", here ? T("Działa, dopóki ta strona jest otwarta na ekranie. Gdy zablokujesz telefon albo przejdziesz do innej aplikacji, urządzenie pamięta ostatnie miejsce.") : T("Telefon podaje wtedy urządzeniu, gdzie jesteś, dopóki strona jest otwarta.")),
        h("div.btns", field(T("Szerokość"), lat), field(T("Długość"), lon)),
        h("div.btns", btn(T("Zapisz wpisane"), "check", function () { if (isNaN(val(lat)) || isNaN(val(lon))) { toast(T("Wpisz obie liczby, np. 52,4064 i 16,9252.")); return; } Gps.stop(); dev({ lat: val(lat), lon: val(lon) }); }), p && btn(T("Usuń położenie"), "trash", function () { Gps.stop(); dev({ lat: 999, lon: 999 }, T("Położenie usunięte")); })),
        h("h3", T("Udostępnianie innym")),
        field(T("Wysyłaj do Meshtastic"), h("select.field", { onchange: function () { var v = +this.value, back = this; if (!v) { dev({ share_min: 0 }, T("Udostępnianie wyłączone")); return; } sure(T("Udostępniać położenie?"), T("Zobaczą je wszyscy na głównym kanale Meshtastic, także obcy. Dokładność ustawisz niżej."), T("Udostępniaj"), function () { dev({ share_min: v }, T("Udostępnianie włączone")); }, false); back.value = d.share_min; } }, opts([[0, T("Nie")], [5, T("Co 5 minut")], [15, T("Co 15 minut")], [30, T("Co 30 minut")], [60, T("Co godzinę")], [360, T("Co 6 godzin")], [720, T("Co 12 godzin")], [1440, T("Co 24 godziny")], [2880, T("Co 48 godzin")]], d.share_min)), T("Do godziny: w ruchu tak często, jak wybierzesz, a w miejscu raz na godzinę. Dłuższe odstępy są stałe. Położenie z GPS telefonu musi być świeższe niż pół godziny; starsze czeka, aż znów otworzysz tę stronę.")),
        toggle(T("Dołączaj do ogłoszeń MeshCore"), T("MeshCore wysyła położenie razem z ogłoszeniem."), mc.position, function (on) { net("mc", { position: on }); }),
        field(T("Jak dokładnie"), h("select.field", { onchange: function () { dev({ share_bits: +this.value }); } }, opts([[32, T("Dokładnie")], [19, T("Z dokładnością ±50 m")], [16, T("Z dokładnością ±350 m")], [14, T("Z dokładnością ±1,5 km")], [13, T("Z dokładnością ±3 km")]], d.share_bits)), T("Dotyczy obu sieci. Na Twojej mapie zawsze widać dokładne miejsce.")),
        p && btn(T("Wyślij teraz do Meshtastic"), "send", function () { sure(T("Wysłać położenie?"), T("Zobaczą je wszyscy na głównym kanale Meshtastic."), T("Wyślij"), function () { act("position", {}, T("Wysłano położenie")).catch(quiet); }, false); }));
    }
    function wifiCard(N, d, st) {
      var w = st.wifi, ssid = text(d.ap_ssid, 32), pass = text("", 63, { type: "password", placeholder: d.ap_locked ? T("ustawione; wpisz nowe, żeby zmienić") : T("brak, sieć jest otwarta"), autocomplete: "new-password" }), host = text(d.host, 24);
      var state = w.sta === "up" ? T("Połączono z siecią {0}, adres {1}.", d.ssid, w.ip) : w.sta === "connecting" ? T("Łączę z siecią {0}…", d.ssid) : w.sta === "failed" ? T(w.error || T("Nie udało się połączyć.")) + " " + T("Działa własna sieć.") : T("Działa własna sieć {0}.", d.ap_ssid);
      return card("wifi_3", "Wi-Fi", h("p" + (w.sta === "failed" ? ".note.bad" : ".note"), state),
        h("div.btns", btn(d.join ? T("Zmień sieć") : T("Połącz z inną siecią"), "globe", joinSheet, "primary"), d.join && btn(T("Odłącz"), "wifi_off", function () { sure(T("Odłączyć od sieci?"), T("Urządzenie wróci do własnej sieci {0}. Trzeba będzie się na nią przełączyć.", d.ap_ssid), T("Odłącz"), function () { dev({ join: false }); }); })),
        field(T("Nazwa własnej sieci"), ssid), field(T("Hasło własnej sieci"), pass, d.ap_locked ? "" : T("Teraz każdy w zasięgu może wejść, czytać wiadomości i pisać w Twoim imieniu. Hasło ma od 8 znaków.")),
        h("div.btns", btn(T("Zapisz własną sieć"), "check", function () {
          var b = { ap_ssid: ssid.value.trim() };
          if (pass.value) b.ap_pass = pass.value;
          if (pass.value && pass.value.length < 8) { toast(T("Hasło musi mieć co najmniej 8 znaków.")); return; }
          sure(T("Zmienić własną sieć?"), T(pass.value ? T("Jeśli jesteś z nią teraz połączony, połącz się ponownie z siecią „{0}” nowym hasłem.") : T("Jeśli jesteś z nią teraz połączony, połącz się ponownie z siecią „{0}”."), b.ap_ssid), T("Zmień"), function () { dev(b); }, false);
        }), d.ap_locked && btn(T("Usuń hasło"), "lock", function () { sure(T("Otworzyć sieć?"), T("Każdy w zasięgu będzie mógł wejść bez hasła."), T("Otwórz"), function () { dev({ ap_pass: "" }); }); })),
        field(T("Adres strony"), h("div.btns", { style: "flex-wrap:nowrap" }, host, btn(T("Zapisz"), null, function () { dev({ host: host.value.trim().toLowerCase() }, T("Nowy adres: {0}", "http://" + host.value.trim().toLowerCase() + ".local")); })), T("Strona otwiera się pod {0}", "http://" + d.host + ".local")),
        field(T("Wyłącz Wi-Fi, gdy nikt nie korzysta"), h("select.field", { onchange: function () { dev({ sleep_min: +this.value }); } }, opts([[0, T("Nigdy")], [10, T("Po 10 minutach")], [30, T("Po pół godzinie")], [120, T("Po 2 godzinach")]], d.sleep_min)), T("Układ jest wtedy chłodniejszy, a odbiór działa dalej. Wi-Fi wraca po naciśnięciu przycisku BOOT.")),
        h("p.note", T("Gdy nie możesz się dostać do urządzenia, przytrzymaj BOOT przez 5 sekund: wróci otwarta własna sieć, a PIN strony zniknie.")));
    }
    function joinSheet() {
      var name = text("", 32, { placeholder: T("Nazwa sieci") }), pass = text("", 64, { type: "password", placeholder: T("Hasło"), autocomplete: "off" }), out = h("div"), list = wifiList(function (n) { name.value = n.ssid; pass.disabled = n.open; if (!n.open) pass.focus(); });
      sheet(T("Połącz z siecią Wi-Fi"), [list, name, h("label.check", h("input", { type: "checkbox", onchange: function () { pass.type = this.checked ? "text" : "password"; } }), T("Pokaż hasło")), pass, out], [btn(T("Szukaj ponownie"), "refresh", list.reload), btn(T("Połącz"), "check", function () {
        if (!name.value.trim()) { toast(T("Wybierz sieć z listy albo wpisz jej nazwę.")); return; }
        out.textContent = ""; add(out, h("p.note", T("Zapisuję…")));
        api("cfg/dev", { ssid: name.value, pass: pass.disabled ? "" : pass.value }).then(function () { wifiWatch(out, name.value, function () { load(); }); }).catch(function (e) { out.textContent = ""; add(out, h("p.note.bad", e.message)); });
      }, "primary")]);
    }
    // ---- channels
    function b64(a) { return btoa(String.fromCharCode.apply(null, a)); }
    function pbBytes(f, a) { return [f << 3 | 2, a.length].concat(Array.prototype.slice.call(a)); }
    function mtLink(c, preset) {
      var modem = { ShortFast: 6, ShortSlow: 5, MediumFast: 4, MediumSlow: 3, LongFast: 0 }[preset], one = pbBytes(2, unhex(c.key)).concat(c.own ? pbBytes(3, new TextEncoder().encode(c.name)) : []);
      var lora = [8, 1].concat(modem ? [16, modem] : [], [56, 3, 64, 3, 72, 1]), all = pbBytes(1, one).concat(pbBytes(2, lora));
      return "https://meshtastic.org/e/#" + b64(new Uint8Array(all)).replace(/\+/g, "-").replace(/\//g, "_").replace(/=+$/, "");
    }
    function mtRead(link) {
      var s = link.split("#")[1].split("?")[0].replace(/-/g, "+").replace(/_/g, "/"), d = Uint8Array.from(atob(s), function (c) { return c.charCodeAt(0); }), out = [];
      var walk = function (a, f) { for (var i = 0; i < a.length;) { var v = function () { var r = 0, k = 1, b; do { b = a[i++]; r += (b & 127) * k; k *= 128; } while (b & 128); return r; }, t = v(), w = t & 7; if (w === 2) { var n = v(); f(t >> 3, a.slice(i, i + n)); i += n; } else if (w === 0) f(t >> 3, v()); else if (w === 5) i += 4; else if (w === 1) i += 8; else return; } };
      walk(d, function (f, x) { if (f === 1) { var c = { name: "", key: "01" }; walk(x, function (g, y) { if (g === 2) c.key = tohex(y); if (g === 3) c.name = new TextDecoder().decode(y); }); out.push(c); } });
      return out;
    }
    function chanCard(mt, mc) {
      var part = function (n) {
        return [h("b", NETS[n.id]), n.chans.map(function (c, i) {
          return h("div.chan", icon(c.open ? "hash" : "lock"), h("span.grow", h("b", c.name), h("small", (c.open ? T("publiczny") : T("własny klucz")) + (nerd() ? " · " + T("skrót {0}", "0x" + tohex([c.hash])) + " · " + T("klucz {0}", c.key || T("brak")) : ""))),
            iconBtn(c.mute ? "volume_off" : "volume", c.mute ? T("Włącz powiadomienia") : T("Wycisz"), function () { act("chan", { net: n.id, mute: i }).then(load).catch(quiet); }),
            (n.id === "mt" ? [mt.preset].concat(mt.preset2 >= 0 ? mt.preset2 : []) : [-1]).map(function (p, k, all) {
              var name = p >= 0 ? C.presets[p].name : "", t = T("Kopiuj link do udostępnienia") + (all.length > 1 ? " (" + name + ")" : "");
              return iconBtn("link", t, function () { copy(p >= 0 ? mtLink(c, name) : "meshcore://channel/add?" + q({ name: c.name, secret: c.key }), T("Link kanału skopiowany") + (all.length > 1 ? " (" + name + ")" : "")); });
            }),
            i > 0 && iconBtn("trash", T("Usuń kanał"), function () { sure(T("Usunąć kanał?"), T("Kanał {0} zniknie razem z kluczem. Wiadomości zostaną w pamięci, ale zobaczysz je dopiero po ponownym dodaniu kanału.", c.name), T("Usuń"), function () { act("chan", { net: n.id, del: i }, T("Kanał usunięty")).then(load).catch(quiet); }); }));
        })];
      };
      return card("hash", T("Kanały"), part(mt), part(mc), btn(T("Dodaj kanał"), "plus", addChan, "primary"));
    }
    function addChan() {
      var id = S.net, name = text("", 23, { placeholder: T("Nazwa") }), key = text("", 64, { placeholder: T("Klucz (puste: publiczny)") }), link = text("", 900, { placeholder: T("https://meshtastic.org/e/#… lub meshcore://…") }), tip = h("p.note");
      var sel = h("select.field", { oninput: function () { id = this.value; hint(); } }, opts([["mt", "Meshtastic"], ["mc", "MeshCore"]], id));
      function hint() { tip.textContent = id === "mt" ? T("Nazwa do 11 znaków. Klucz w base64 albo szesnastkowo: 16 lub 32 bajty.") : T("Kanał otwarty: wpisz #nazwa bez klucza. Kanał prywatny: nazwa i klucz 16 bajtów."); }
      hint();
      var one = function (n, c) { return api("chan", { net: n, name: c.name, key: c.key }); };
      var end = function (p) { p.then(function () { closeSheet(); toast(T("Kanał dodany")); poll(true); load(); }).catch(function (e) { toast(e.message); }); };
      sheet(T("Dodaj kanał"), [field(T("Z linku od znajomego"), link), h("p.note", T("albo ręcznie:")), sel, name, key, tip, btn(T("Wylosuj klucz prywatny"), "key", function () { var a = new Uint8Array(id === "mt" ? 32 : 16); crypto.getRandomValues(a); key.value = tohex(a); })], [btn(T("Dodaj"), "check", function () {
        var l = link.value.trim();
        try {
          if (/^meshcore:\/\/channel\/add/.test(l)) { var u = new URLSearchParams(l.split("?")[1]); end(one("mc", { name: u.get("name") || "", key: u.get("secret") || "" })); }
          else if (l.indexOf("#") > 0) { var cs = mtRead(l).filter(function (c) { return !(c.name === "" && c.key === "01"); }); if (!cs.length) throw 0; end(cs.reduce(function (p, c) { return p.then(function () { return one("mt", c); }); }, Promise.resolve())); }
          else if (l) throw 0;
          else end(one(id, { name: name.value.trim(), key: key.value.trim() }));
        } catch (e) { toast(T("W tym linku nie ma kanału do dodania.")); }
      }, "primary")]);
    }
    function presets(N) { return C.presets.map(function (p, i) { return [i, p.name + (p.name === "ShortSlow" ? " " + T("(polskie sieci)") : p.name === "LongFast" ? " " + T("(domyślny na świecie)") : "") + (N ? ", SF" + p.sf : "")]; }); }
    function radioCard(N, d, mt, mc) {
      var hours = [[0, T("Tylko ręcznie")], [3, T("Co 3 godziny")], [6, T("Co 6 godzin")], [12, T("Co 12 godzin")], [24, T("Co 24 godziny")], [48, T("Co 48 godzin")]], region = text(mc.region, 23, { placeholder: T("np. pl") });
      return card("lora", T("Nadawanie i odbiór"), field(T("Kraj"), h("select.field", { onchange: function () { dev({ country: this.value }); } }, opts(d.country ? LANDS : LANDS.concat([["", T("— wybierz —")]]).reverse().filter(function (x, i) { return i === 0 || x[0]; }).slice(0, 1).concat(LANDS), d.country)), T("Od kraju zależy, czy w tym paśmie wolno nadawać.")),
        field(T("Profil Meshtastic 1"), h("select.field", { onchange: function () { var v = +this.value; net("mt", mt.preset2 === v ? { preset: v, preset2: mt.preset } : { preset: v }); } }, opts(presets(N), mt.preset)), T("Musi być taki sam jak u osób, z którymi piszesz.")),
        field(T("Profil Meshtastic 2 (nieobowiązkowy)"), h("select.field", { onchange: function () { net("mt", { preset2: +this.value }); } }, opts([[-1, T("Wyłączony")]].concat(presets(N).filter(function (p) { return p[0] !== mt.preset; })), mt.preset2)), T("Urządzenie słucha wtedy obu profili naraz, a w czacie każdy ma osobne kanały. Ogłoszenia idą do obu, położenie tylko do pierwszego.")),
        mt.preset2 >= 0 && C.presets[mt.preset].sf + C.presets[mt.preset2].sf > 20 && h("p.note.warn", T("MediumSlow i LongFast razem to najwięcej, ile urządzenie potrafi policzyć. Przy dużym ruchu część pakietów może przepaść.")),
        toggle(T("Potwierdzaj wiadomości prywatne"), T("Nadawca zobaczy, że wiadomość dotarła."), mt.ack && mc.ack, function (on) { act("cfg/net", { net: "mt", ack: on }).then(function () { return net("mc", { ack: on }); }).catch(quiet); }),
        toggle(T("Odpowiadaj na pytania innych węzłów"), T("Meshtastic: nazwa, klucz i trasa, a położenie tylko, gdy je wpiszesz."), mt.answer, function (on) { net("mt", { answer: on }); }),
        field(T("Ogłaszaj się w Meshtastic"), h("select.field", { onchange: function () { net("mt", { announce_h: +this.value }); } }, opts(hours, mt.announce_h))),
        field(T("Ogłaszaj się w MeshCore"), h("select.field", { onchange: function () { net("mc", { announce_h: +this.value }); } }, opts(hours, mc.announce_h))),
        N && field(T("Przeskoki wiadomości Meshtastic"), h("select.field", { onchange: function () { net("mt", { hops: +this.value }); } }, opts([0, 1, 2, 3, 4, 5, 6, 7].map(function (x) { return [x, String(x)]; }), mt.hops)), T("Ile razy inne węzły mogą przekazać Twoją wiadomość. Zwykle 3.")),
        N && [["mt", mt], ["mc", mc]].map(function (x) { return field(T("Moc {0}", NETS[x[0]]), h("select.field", { onchange: function () { net(x[0], { dbm: +this.value }); } }, opts([22, 20, 17, 14, 10, 5, 0].concat([22, 20, 17, 14, 10, 5, 0].indexOf(x[1].dbm) < 0 ? [x[1].dbm] : []).map(function (p) { return [p, p + " dBm (" + Math.round(Math.pow(10, p / 10)) + " mW)"]; }), x[1].dbm))); }),
        N && field(T("Region MeshCore"), h("div.btns", { style: "flex-wrap:nowrap" }, region, btn(T("Zapisz"), null, function () { net("mc", { region: region.value.trim() }); })), T("Puste: wiadomości idą przez całą sieć.")),
        N && h("div.btns", btn(T("Ogłoś tylko sąsiadom (Meshtastic)"), "megaphone", function () { act("announce", { net: "mt", near: true }, T("Ogłoszono sąsiadom")).catch(quiet); }), btn(T("Ogłoś tylko sąsiadom (MeshCore)"), "megaphone", function () { act("announce", { net: "mc", near: true }, T("Ogłoszono sąsiadom")).catch(quiet); })));
    }
    function pageCard(N, d) {
      var pin = text("", 16, { type: "password", placeholder: d.pin ? T("ustawiony; wpisz nowy, żeby zmienić") : T("brak"), autocomplete: "new-password" });
      return card("eye", T("Strona"), field(T("Język"), h("select.field", { onchange: function () { act("cfg/dev", { lang: this.value }).then(function () { location.reload(); }).catch(quiet); } }, opts([["", T("Automatycznie, według kraju radia")]].concat(LANGS), d.lang)), T("Dotyczy wszystkich, którzy otwierają tę stronę.")), field(T("Wygląd"), h("select.field", { id: "theme-sel", onchange: function () { setTheme(this.value); } }, opts([["", T("Jak w telefonie")], ["dark", T("Ciemny")], ["light", T("Jasny")]], stored("theme") || ""))),
        toggle(T("Dźwięk nowej wiadomości"), T("Gdy ta strona jest otwarta."), stored("sound") === "1", function (on) { stored("sound", on ? "1" : "0"); if (on) beep(); }),
        toggle(T("Podkład mapy z internetu"), T("Obrazy map pobiera Twój telefon z OpenStreetMap, które widzi wtedy oglądany obszar."), d.tiles, function (on) { dev({ tiles: on }); }),
        field(T("PIN do strony"), h("div.btns", { style: "flex-wrap:nowrap" }, pin, btn(T("Zapisz"), null, function () { if (pin.value.length < 4) { toast(T("PIN musi mieć od 4 do 16 znaków.")); return; } dev({ pin: pin.value }, T("PIN ustawiony")); })), T("Przyda się, gdy z sieci korzystają też inni.")), d.pin && btn(T("Usuń PIN"), "trash", function () { dev({ pin: "" }, T("PIN usunięty")); }));
    }
    function deviceCard(N, d, st) {
      var file = h("input", { type: "file", accept: ".bin", hidden: true, onchange: function () { if (file.files[0]) update(file.files[0]); file.value = ""; } });
      var keys = h("input", { type: "file", accept: ".json,application/json", hidden: true, onchange: function () { var f = file2(keys); if (!f) return; f.text().then(function (t) { var j; try { j = JSON.parse(t); } catch (e) { toast(T("To nie jest kopia kluczy.")); return; } sure(T("Przywrócić klucze?"), T("Urządzenie przejmie tożsamość z kopii i uruchomi się ponownie. Obecne klucze przepadną."), T("Przywróć"), function () { act("identity", j, T("Przywrócono, uruchamiam ponownie")).catch(quiet); }); }); } });
      function file2(i) { var f = i.files[0]; i.value = ""; return f; }
      return card("chip", T("Urządzenie"), facts([[T("Program"), st.version], [T("Działa od"), span(st.up)], [T("Nadawanie w tej godzinie"), T("{0} z {1}", fix(st.air_ms / 1000, 1), st.air_limit / 1000 + " s")]]), file, keys,
        h("div.btns", btn(T("Aktualizuj z pliku"), "update", function () { file.click(); }), btn(T("Uruchom ponownie"), "refresh", function () { sure(T("Uruchomić ponownie?"), T("Potrwa to kilka sekund. Wiadomości zostają."), T("Uruchom"), function () { act("restart", {}, T("Uruchamiam ponownie")).catch(quiet); }, false); })),
        h("div.btns", btn(T("Kopia kluczy"), "key", function () { sure(T("Zapisać klucze prywatne?"), T("Kto ma ten plik, może czytać Twoje prywatne wiadomości i podszywać się pod Ciebie. Trzymaj go bezpiecznie."), T("Zapisz plik"), function () { api("identity").then(function (j) { save("multimesh-klucze.json", JSON.stringify(j, null, 1)); }).catch(function (e) { toast(e.message); }); }, false); }), btn(T("Przywróć klucze"), "key", function () { keys.click(); })),
        btn(T("Ustawienia fabryczne"), "trash", function () { sure(T("Usunąć wszystko?"), T("Znikną wiadomości, węzły, klucze i ustawienia. Tego nie da się cofnąć."), T("Usuń wszystko"), function () { act("factory", { sure: "tak" }, T("Usuwam i uruchamiam ponownie")).catch(quiet); }); }, "danger"));
    }
    function update(f) {
      var out = h("p", T("Wysyłam {0} ({1})… Nie wyłączaj urządzenia.", f.name, size(f.size)));
      sheet(T("Aktualizacja"), out);
      fetch("/api/update", { method: "POST", headers: { "X-Wmm": "1", "Content-Type": "application/octet-stream" }, body: f }).then(function (r) { return r.json().then(function (j) { if (!r.ok) throw new Error(T(j.error)); }); })
        .then(function () { out.textContent = T("Zapisano. Urządzenie uruchamia nowy program, strona odświeży się sama."); setTimeout(function () { location.reload(); }, 12000); }).catch(function (e) { out.textContent = e.message || T("Nie udało się wysłać pliku."); });
    }
    function aboutCard(st) {
      return card("info", T("O urządzeniu"), h("p.note", T("Wayven Multi Mesh odbiera Meshtastic i MeshCore jednocześnie przez jedno radio Semtech LR2021. Jest cichym klientem: nie przekazuje cudzych pakietów.")),
        h("p.note", T("Meshtastic® jest znakiem towarowym Meshtastic LLC, MeshCore™ znakiem projektu MeshCore, a LoRa® znakiem Semtech Corporation. To urządzenie nie jest ich produktem. Korzysta z Monocypher (BSD-2/CC0), esp-dsp i ESP-IDF (Apache 2.0) oraz czcionki Montserrat (OFL). Mapy: © autorzy OpenStreetMap (ODbL).")));
    }
    load();
    return { state: quiet, refresh: load };
  };

  // ---------------------------------------------------------------- where this phone is

  // Browsers tell that only to a page that came encrypted, so this runs on https://; the plain page
  // sends people there.
  var Gps = (function () {
    var G = { error: "", at: 0 }, watch = null, last = null;
    G.on = function () { return window.isSecureContext && stored("gps") === "1"; };
    G.ask = function () {
      if (window.isSecureContext && navigator.geolocation) { G.begin(true); return; }
      var to = "https://" + location.hostname + "/?gps=1#/ustawienia";
      sheet(T("GPS tego telefonu"), [h("p", T("Przeglądarka podaje położenie tylko stronie szyfrowanej. Urządzenie ma taką stronę, ale samo wystawiło sobie certyfikat, więc za pierwszym razem zobaczysz ostrzeżenie.")),
        h("ol.how", h("li", T("Dotknij „Otwórz stronę szyfrowaną”.")), h("li", T("Na iPhonie: „Pokaż szczegóły”, potem „odwiedź tę witrynę”. Na Androidzie: „Zaawansowane”, potem „Otwórz stronę”.")), h("li", T("Zgódź się na dostęp do lokalizacji."))),
        h("p.note", T("Ostrzeżenie jest tu spodziewane: łączysz się z urządzeniem, które trzymasz w ręku. Przy innych stronach w internecie go nie pomijaj.")),
        h("p.note", T("Jeśli strona otworzyła się sama po połączeniu z siecią, wpisz adres {0} w Safari albo Chrome. W tamtym oknie GPS nie działa.", location.host))],
        [btn(T("Otwórz stronę szyfrowaną"), "lock", function () { location.href = to; }, "primary")]);
    };
    function got(p) {
      var c = p.coords, here = { lat: c.latitude, lon: c.longitude };
      G.error = "";
      if (last && Date.now() - G.at < 10000) return;
      if (last && Date.now() - G.at < 60000 && metres(last, here) < 25) return;
      var first = !last;
      G.at = Date.now(); last = here;
      api("gps", { lat: +here.lat.toFixed(6), lon: +here.lon.toFixed(6), acc: Math.round(c.accuracy || 0) }).then(function () { if (first) { toast(T("Położenie z telefonu działa.")); poll(true); if (S.view && S.view.name === "ustawienia") S.view.refresh(); } }).catch(function () { last = null; });
    }
    function failed(e) {
      G.error = e.code === 1 ? T("Przeglądarka nie ma zgody na lokalizację. iPhone: Ustawienia > Prywatność > Usługi lokalizacji > Safari. Potem odśwież stronę.") : T("Telefon nie zna jeszcze swojego położenia. Wyjdź na otwartą przestrzeń.");
      toast(G.error);
      if (e.code === 1) { G.stop(); if (S.view && S.view.name === "ustawienia") S.view.refresh(); }
    }
    G.begin = function (ask) {
      if (!window.isSecureContext || !navigator.geolocation) return;
      stored("gps", "1");
      if (watch != null) navigator.geolocation.clearWatch(watch);
      last = null;
      watch = navigator.geolocation.watchPosition(got, failed, { enableHighAccuracy: true, maximumAge: 10000, timeout: 60000 });
      if (ask) act("cfg/dev", { gps: true }, T("Czekam na położenie z telefonu…")).then(function () { if (S.view && S.view.refresh) S.view.refresh(); }).catch(quiet);
    };
    G.stop = function () { stored("gps", "0"); if (watch != null) navigator.geolocation.clearWatch(watch); watch = null; last = null; };
    // A phone stops telling while the page is in the background: start again on the way back.
    document.addEventListener("visibilitychange", function () { if (!document.hidden && G.on()) G.begin(false); });
    return G;
  })();

  // ---------------------------------------------------------------- first start and PIN

  var wizard = false;
  function startWizard() {
    wizard = true;
    var w = $("wiz"), step = 0, D = { name: "", country: "PL", way: "own", ssid: "", pass: "", ap: "" }, net = S.st.wifi;
    $("app").hidden = true; w.hidden = false;
    function page(title, lead, body, next, label) {
      w.textContent = "";
      var err = h("p.note.bad"), go1 = btn(label || T("Dalej"), null, function () { err.textContent = ""; var r = next(); if (r && r.then) { go1.disabled = true; r.catch(function (e) { err.textContent = e.message; }).then(function () { go1.disabled = false; }); } else if (typeof r === "string") err.textContent = r; }, "primary");
      add(w, h("div.card", h("div.logo", logo()), h("div.steps", [0, 1, 2, 3].map(function (i) { return h("i" + (i <= step ? ".on" : "")); })), h("h1", title), h("p", lead), body, err, h("div.btns", step > 0 && step < 3 && btn(T("Wstecz"), null, function () { step--; show(); }), go1)));
      w.scrollTop = 0;
      var i = w.querySelector("input.field");
      if (i && window.matchMedia("(hover: hover)").matches) i.focus();
    }
    function choice(list, cur, f) { var b = h("div.choice"); (function draw(c) { b.textContent = ""; list.forEach(function (o) { add(b, h("button" + (o[0] === c ? ".on" : ""), { type: "button", "aria-pressed": String(o[0] === c), onclick: function () { f(o[0]); draw(o[0]); } }, icon(o[1]), h("span", h("b", o[2]), h("small", o[3])))); }); })(cur); return b; }
    function show() { [name, land, wifi, end][step](); }
    function name() {
      var i = text(D.name, 24, { placeholder: T("np. Ania z Poznania") });
      page(T("Witaj!"), T("To urządzenie rozmawia w dwóch sieciach radiowych naraz: Meshtastic i MeshCore. Najpierw wybierz nazwę, pod którą zobaczą Cię inni."), [h("select.field", { "aria-label": T("Język"), onchange: function () { api("cfg/dev", { lang: this.value }).then(function () { location.reload(); }).catch(quiet); } }, opts(LANGS, LANG)), i], function () { D.name = i.value.trim(); if (!D.name) return T("Wpisz nazwę. Później możesz ją zmienić."); step++; show(); });
    }
    function land() {
      var s = h("select.field", opts(LANDS, D.country));
      page(T("Gdzie jesteś?"), T("Od kraju zależy, czy w paśmie 869 MHz wolno nadawać i jaki profil jest tam w użyciu."), [s, h("p.note", T("To wersja eksperymentalna. Przed wyborem kraju podłącz antenę 868 MHz i sprawdź lokalne przepisy radiowe. Nie polegaj na tym urządzeniu w sytuacjach alarmowych."))], function () { D.country = s.value; step++; show(); });
    }
    function wifi() {
      var box = h("div.set"), ap = text(D.ap, 63, { type: "password", placeholder: T("Hasło, co najmniej 8 znaków (nieobowiązkowe)"), autocomplete: "new-password" }), ssid = text(D.ssid, 32, { placeholder: T("Nazwa sieci") }), pass = text(D.pass, 64, { type: "password", placeholder: T("Hasło sieci"), autocomplete: "off" });
      function draw() {
        box.textContent = "";
        if (D.way === "own") add(box, [field(T("Hasło własnej sieci"), ap, T("Bez hasła każdy w zasięgu może czytać i pisać w Twoim imieniu. Możesz je ustawić też później."))]);
        else add(box, [wifiList(function (n) { ssid.value = n.ssid; pass.disabled = n.open; }), ssid, pass]);
      }
      draw();
      page("Wi-Fi", T("Jak chcesz otwierać tę stronę?"), [choice([["own", "wifi_2", T("Własna sieć urządzenia"), T("Działa wszędzie, bez internetu.")], ["join", "globe", T("Moja sieć Wi-Fi"), T("Strona działa obok internetu, a zegar ustawia się sam. Tylko 2,4 GHz.")]], D.way, function (v) { D.way = v; draw(); }), box], function () {
        D.ap = ap.value; D.ssid = ssid.value; D.pass = pass.disabled ? "" : pass.value;
        if (D.way === "own" && D.ap && D.ap.length < 8) return T("Hasło musi mieć co najmniej 8 znaków albo zostać puste.");
        if (D.way === "join" && !D.ssid.trim()) return T("Wybierz sieć z listy albo wpisz jej nazwę.");
        var mcName = D.name.replace(/[\[\]\\:,?*]/g, "").slice(0, 24);
        return api("cfg/net", { net: "mt", name: D.name, short: shortOf(D.name), preset: D.country === "PL" ? 1 : 4, ack: true }).then(function () { return api("cfg/net", { net: "mc", name: mcName || "Wayven", ack: true }); })
          .then(function () { var b = { country: D.country, setup_done: true }; if (D.way === "join") { b.ssid = D.ssid; b.pass = D.pass; } else if (D.ap) b.ap_pass = D.ap; return api("cfg/dev", b); }).then(function () { step = 3; show(); });
      }, T("Zapisz"));
    }
    function end() {
      var out = h("div.set"), st = S.st;
      if (D.way === "join") wifiWatch(out, D.ssid, function (ok) { if (!ok) add(out, btn(T("Wybierz sieć jeszcze raz"), "refresh", function () { step = 2; show(); })); });
      else add(out, h("div.addr", h("span", D.ap ? T("Sieć ma teraz hasło. Połącz się z nią ponownie, a potem otwórz:") : T("Strona jest zawsze pod adresem:")), h("b", "http://" + (net.ap_ip || "192.168.4.1")), h("span", T("albo {0}", "http://" + st.host + ".local"))));
      page(T("Gotowe"), T("Urządzenie już słucha obu sieci. Lista węzłów zapełni się w ciągu kilku godzin, bo węzły ogłaszają się rzadko."), [out, h("p.note", T("Żeby inni mogli pisać do Ciebie prywatnie, ogłoś się w Ustawieniach."))], function () { wizard = false; w.hidden = true; S.st = null; if (D.way === "join") api("wifi/release", {}).catch(quiet); poll(true); }, T("Otwórz stronę"));
    }
    show();
  }

  function askPin() {
    if (askPin.open) return;
    askPin.open = true;
    var w = $("wiz"), i = text("", 16, { type: "password", autocomplete: "current-password", "aria-label": "PIN" }), err = h("p.note.bad");
    w.hidden = false; w.textContent = "";
    add(w, h("form.card", { onsubmit: function (e) {
      e.preventDefault();
      api("login", { pin: i.value }).then(function (j) { document.cookie = "wmm=" + j.token + "; path=/; SameSite=Strict" + (location.protocol === "https:" ? "; Secure" : ""); askPin.open = false; w.hidden = true; poll(true); }).catch(function (x) { err.textContent = x.message; i.select(); });
    } }, h("div.logo", logo()), h("h1", T("Podaj PIN")), i, err, h("button.btn.primary", { type: "submit" }, T("Wejdź"))));
    i.focus();
  }

  // ---------------------------------------------------------------- frame

  function go(v) { location.hash = "#/" + v; }
  function route() {
    var m = /^#\/([a-z]+)(?:\/(.*))?$/.exec(location.hash) || [0, "czat", ""], v = views[m[1]] ? m[1] : "czat";
    if (S.view && S.view.name === v && S.view.arg) { S.view.arg(m[2]); nav(v); return; }
    if (S.view && S.view.close) S.view.close();
    if (!$("sheet").hidden) closeSheet();
    var root = $("view");
    root.textContent = "";
    S.view = { name: v };
    S.view = views[v](root, m[2]) || {};
    S.view.name = v;
    nav(v);
    window.scrollTo(0, 0);
  }
  function nav(v) { $("rail").querySelectorAll("a").forEach(function (a) { a.classList.toggle("on", a.dataset.v === v); if (a.dataset.v === v) a.setAttribute("aria-current", "page"); else a.removeAttribute("aria-current"); }); }
  function frame() {
    var st = S.st, unread = st.nets[0].unread + st.nets[1].unread, w = st.wifi, chips = $("chips");
    $("nav-unread").hidden = !unread;
    $("nav-unread").textContent = unread > 99 ? "99+" : unread;
    document.title = (unread ? "(" + unread + ") " : "") + "Wayven Multi Mesh";
    $("nav-nerd").hidden = !nerd();
    var R = receivers(), sig = R.map(function (n) { return n.sig ? [n.name, n.sig.snr, n.sf] : n.name; }), gps = Gps.on() ? Gps.error ? "bad" : st.pos && st.pos.age >= 0 && st.pos.age < 300 ? "ok" : "wait" : "";
    var now1 = JSON.stringify([st.radio, sig, gps]);
    if (chips.dataset.now !== now1) {            // only when something changed: a tap must not lose its button
      chips.dataset.now = now1;
      chips.textContent = "";
      add(chips, [gps && h("a.st.one." + gps, { href: "#/ustawienia", title: T("GPS tego telefonu"), "aria-label": T("GPS tego telefonu") }, icon("pin")),
        h("button.st.sig" + (st.radio ? "" : ".bad"), { type: "button", title: T("Radio teraz"), "aria-label": st.radio ? R.map(function (n) { return n.full + ": " + signalWord(n); }).join(", ") : T("Radio nie działa"), onclick: radioSheet },
          st.radio ? R.map(function (n) { return h("span.sg." + n.id, n.id !== "mt2" && h("em", n.net.toUpperCase()), bars(signalLevel(n))); }) : [h("i"), h("span", T("Radio nie działa"))]),
        themeButton()]);
    }
    airStrip(st);
    if (radioBox && radioBox.isConnected) drawRadio();
    if (st.tx_error) toast(T(st.tx_error));
    banner();
  }
  // Signal of one network: the strongest packet of the last quarter of an hour, as 0 to 4 bars.
  function signalLevel(n) { return n.sig ? [1, 2, 3, 4][[3, 8, 15].filter(function (x) { return quality(n.net, n.sig.snr, n.sf).margin >= x; }).length] : 0; }
  function signalWord(n) { return n.sig ? quality(n.net, n.sig.snr, n.sf).word : T("cisza"); }
  function bars(level) { return h("span.bars", { "aria-hidden": "true" }, [1, 2, 3, 4].map(function (i) { return h("i" + (i <= level ? ".on" : "")); })); }
  function isDark() { var t = stored("theme"); return t ? t === "dark" : !window.matchMedia("(prefers-color-scheme: light)").matches; }
  function themeButton() {
    var dark = isDark(), label = dark ? T("Włącz jasny wygląd") : T("Włącz ciemny wygląd");
    return h("button.st.one", { type: "button", id: "theme-btn", title: label, "aria-label": label, onclick: function () { setTheme(isDark() ? "light" : "dark"); } }, icon(dark ? "sun" : "moon"));
  }
  function setTheme(t) {
    stored("theme", t); theme(t);
    var b = $("theme-btn"), f = $("theme-sel");
    if (b) b.replaceWith(themeButton());
    if (f) f.value = t;
    window.dispatchEvent(new Event("resize"));          // the charts are drawn in the colours of the page
  }
  function airLevel(st) { var x = st.air_ms / (st.air_limit || 1); return x < 0.7 ? "ok" : x < 0.95 ? "warn" : "bad"; }
  // How much of this hour's allowance our own sending has used.
  function airStrip(st) {
    var e = $("air"), part = Math.min(1, st.air_ms / (st.air_limit || 1)), text = st.tx ? T("{0} z {1}", fix(st.air_ms / 1000, 1), Math.round(st.air_limit / 1000) + " s") : T("sam odbiór");
    var key = text + part.toFixed(3);
    if (e.dataset.now === key) return;
    e.dataset.now = key;
    e.textContent = "";
    e.setAttribute("aria-label", T("Airtime w tej godzinie: {0}", text));
    add(e, [h("span", "Airtime"), h("div.m-bar." + airLevel(st), h("i", { style: "width:" + (part > 0 ? Math.max(0.8, part * 100) : 0) + "%" })), h("b", text)]);
  }
  var radioBox = null, radioStats = null, radioAt = 0;
  function radioSheet() {
    radioBox = h("div.blks");
    radioStats = null; radioAt = 0;
    drawRadio();
    sheet(T("Radio teraz"), radioBox, nerd() ? [btn(T("Pokaż liczniki"), "signal", function () { nerdTab = "liczniki"; stored("nerdtab", nerdTab); closeSheet(); go("nerd"); })] : null, function () { radioBox = null; });
  }
  function drawRadio() {
    var st = S.st, box = radioBox, out = [];
    if (Date.now() - radioAt > 8000) { radioAt = Date.now(); api("stats").then(function (j) { radioStats = j; if (radioBox === box) drawRadio(); }).catch(quiet); }
    receivers().forEach(function (n) {
      var s = n.sig, q = s && quality(n.net, s.snr, n.sf);
      out.push(block("signal", n.full, null, s ? [meter("SNR", fix(s.snr, 0) + " dB", (s.snr + 20) / 35, { level: q.level, word: T("{0}, zapas {1} dB", q.word, fix(Math.max(0, q.margin), 0)), lo: "−20", hi: "+15", mark: ((SNR_MIN[n.sf] || -10) + 20) / 35 }),
        meter("RSSI", fix(s.rssi, 0) + " dBm", (s.rssi + 130) / 100, { lo: T("−130 cicho"), hi: T("−30 tuż obok") }),
        h("p.note", T("Najmocniejszy pakiet z ostatnich 15 minut ({0}).", plural(s.n, "pakiet|pakiety|pakietów")) + " " + T("Ostatni: SNR {0} dB, RSSI {1} dBm, {2}.", fix(s.last_snr, 0), fix(s.last_rssi, 0), ago(now() - n.heard_s)))]
        : h("p.note", st.radio ? T("Przez ostatnie 15 minut nic nie było słychać.") : T("Radio nie odbiera"))));
    });
    var part = st.air_ms / (st.air_limit || 1), own = st.tx ? [meter(T("Nasze nadawanie w tej godzinie"), fix(st.air_ms / 1000, 1) + " s", part, { level: airLevel(st), lo: "0", hi: Math.round(st.air_limit / 1000) + " s" }),
      h("p.note", T("W tym paśmie wolno nadawać najwyżej 10% czasu, czyli 360 s w godzinie. Urządzenie samo pilnuje limitu i z zapasem kończy na {0} s.", Math.round(st.air_limit / 1000)))] : h("p.note", T("W wybranym kraju nadawanie w tym paśmie nie jest dozwolone. Działa sam odbiór."));
    var H = radioStats && radioStats.hist, busy = H && [0, 1].map(function (k) {
      var l = H.air.slice(-2), ms = l.reduce(function (a, x) { return a + x[k] + (k ? 0 : x[3]); }, 0);
      return Math.min(100, ms / ((H.now + (l.length - 1) * H.step) * 10 || 1));
    });
    out.push(block("lora", "Airtime", null, own, busy && busy.map(function (v, k) { return meter(T("Zajętość eteru: {0}", k ? "MeshCore" : "Meshtastic"), fix(v, 1) + "%", v / 100, { level: v < 25 ? "ok" : v < 50 ? "warn" : "bad", word: v < 25 ? T("swobodnie") : v < 50 ? T("tłoczno") : T("przeciążony"), lo: "0%", hi: "100%" }); }),
      busy && h("p.note", T("Zajętość liczy pakiety, które urządzenie usłyszało w ostatnich kilkunastu minutach."))));
    box.textContent = "";
    add(box, out);
  }
  function banner(lost) {
    var b = $("banner"), st = S.st, t = "", bad = false, a = null;
    if (lost) { t = T("Brak połączenia z urządzeniem. Próbuję ponownie…"); bad = true; }
    else if (!st.radio && st.up > 20) { t = T("Moduł radiowy nie odbiera. Sprawdź przewody do Core2021 i uruchom urządzenie ponownie."); bad = true; }
    else if (!st.tx) { t = T("Działa sam odbiór. Żeby pisać, wybierz kraj."); a = btn(T("Ustaw"), null, function () { go("ustawienia"); }); }
    b.hidden = !t;
    b.className = "banner" + (bad ? " bad" : "");
    b.textContent = "";
    if (t) add(b, [icon("warning"), h("span", t), a]);
  }
  var pollTimer = 0, polling = false, seen = -1;
  function poll(soon) {
    clearTimeout(pollTimer);
    if (polling) { pollTimer = setTimeout(poll, 300); return; }
    polling = true;
    api("state").then(function (st) {
      S.fails = 0;
      if (S.boot && S.boot !== st.boot && S.version !== st.build) { location.reload(); return; }
      if (st.lang && window.WMM_LANG && st.lang !== window.WMM_LANG) { location.reload(); return; }
      if (!S.boot || S.boot !== st.boot || Math.abs(st.now - now()) > 5) sendTime();
      S.boot = st.boot; S.version = st.build;
      var first = !S.st, unread = st.nets[0].unread + st.nets[1].unread;
      S.st = st;
      if (!st.setup && !wizard) { startWizard(); return; }
      if (first) {
        $("app").hidden = false;
        route();
        if (/[?&]gps=1/.test(location.search) && window.isSecureContext && !Gps.on()) sheet(T("GPS tego telefonu"), h("p", T("Jesteś na stronie szyfrowanej. Telefon zapyta teraz o zgodę na lokalizację.")), [btn(T("Włącz GPS"), "locate", function () { closeSheet(); Gps.begin(true); }, "primary")]);
        else if (Gps.on()) Gps.begin(false);
      }
      frame();
      if (seen >= 0 && unread > seen && stored("sound") === "1") beep();
      seen = unread;
      if (S.view && S.view.state) S.view.state();
    }).catch(function (e) { if (e.status !== 401 && ++S.fails > 1) { if (S.st) banner(true); else offline(e.message); } }).then(function () {
      polling = false;
      pollTimer = setTimeout(poll, S.fails ? 3000 : document.hidden ? 15000 : 2000);
    });
  }
  function offline(t) { var v = $("view"); $("app").hidden = false; v.textContent = ""; add(v, h("p.mesh-empty", t)); }
  function sendTime() { api("time", { now: Math.round(now()) }).catch(quiet); }
  function beep() {
    try {
      var c = beep.c = beep.c || new (window.AudioContext || window.webkitAudioContext)(), o = c.createOscillator(), g = c.createGain();
      o.frequency.value = 880; g.gain.setValueAtTime(0.12, c.currentTime); g.gain.exponentialRampToValueAtTime(0.001, c.currentTime + 0.35);
      o.connect(g); g.connect(c.destination); o.start(); o.stop(c.currentTime + 0.36);
    } catch (e) { /* no sound here */ }
  }
  function theme(t) { if (t) document.documentElement.setAttribute("data-theme", t); else document.documentElement.removeAttribute("data-theme"); }
  theme(stored("theme"));
  document.documentElement.lang = LANG;
  $("air").addEventListener("click", radioSheet);
  window.matchMedia("(prefers-color-scheme: light)").addEventListener("change", function () { var b = $("theme-btn"); if (b) b.replaceWith(themeButton()); });
  document.querySelectorAll("[data-t]").forEach(function (e) { e.textContent = T(e.textContent); });
  document.querySelectorAll("[data-logo]").forEach(function (e) { add(e, logo()); });
  window.addEventListener("hashchange", function () { if (S.st && !wizard) route(); });
  document.addEventListener("visibilitychange", function () { if (!document.hidden) poll(); });
  poll();
})();
