const store = {
  get user() { return localStorage.getItem("pt_user") || ""; },
  get token() { return localStorage.getItem("pt_token") || ""; },
  setSession(user, token) {
    localStorage.setItem("pt_user", user);
    localStorage.setItem("pt_token", token);
  },
  clear() {
    localStorage.removeItem("pt_user");
    localStorage.removeItem("pt_token");
  },
  localPct(docId) {
    const raw = localStorage.getItem("pt_pct_" + docId);
    return raw ? JSON.parse(raw) : null;
  },
  setLocalPct(docId, percentage, updatedAt) {
    localStorage.setItem("pt_pct_" + docId, JSON.stringify({ percentage, updatedAt }));
  },
};

const state = {
  books: [],
  query: "",
  tab: "all",
  sort: localStorage.getItem("pt_sort") || "added_desc",
  covers: {},
  current: null,
  finished: false,
  detail: null,
  text: "",
  pages: [],
  page: 0,
  pushTimer: 0,
};

function authHeaders(extra) {
  return Object.assign({ "X-Auth-User": store.user, "X-Auth-Key": store.token }, extra || {});
}

async function api(path, options) {
  const res = await fetch(path, options);
  const type = res.headers.get("Content-Type") || "";
  if (type.includes("application/json")) {
    const data = await res.json();
    if (!res.ok) {
      const err = new Error(data.error || res.statusText);
      err.status = res.status;
      throw err;
    }
    return data;
  }
  if (!res.ok) throw new Error(res.statusText);
  return res;
}

function pct(n) { return Math.round((n || 0) * 100) + "%"; }
function isFinished(book) { return !!(book && (book.finished || (book.percentage || 0) >= 0.99)); }
function langName(code) {
  return ({ ru: "Русский", en: "English" }[code] || code || "—");
}
function formatSize(n) {
  if (!n) return "—";
  if (n < 1024 * 1024) return (n / 1024).toFixed(1) + " KB";
  return (n / (1024 * 1024)).toFixed(1) + " MB";
}
function formatDate(ts) {
  if (!ts) return "—";
  const d = new Date(ts * 1000);
  return d.toLocaleDateString("ru-RU");
}

async function login(username, password) {
  const data = await api("/v1/auth/login", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify({ username, password, device: "web" }),
  });
  store.setSession(data.username, data.token);
}

async function loadBooks() {
  const data = await api("/v1/books", { headers: authHeaders() });
  state.books = data.books || [];
}

function filteredBooks() {
  const q = state.query.trim().toLowerCase();
  let list = state.books.slice();
  if (state.tab === "fav") list = list.filter((b) => b.favorite);
  if (state.tab === "done") list = list.filter((b) => isFinished(b));
  if (q) {
    list = list.filter((b) =>
      (b.title || "").toLowerCase().includes(q) ||
      (b.author || "").toLowerCase().includes(q) ||
      (b.series || "").toLowerCase().includes(q) ||
      (b.filename || "").toLowerCase().includes(q)
    );
  }
  const cmp = {
    added_desc: (a, b) => (b.added_at || 0) - (a.added_at || 0),
    added_asc: (a, b) => (a.added_at || 0) - (b.added_at || 0),
    opened_desc: (a, b) => (b.opened_at || b.updated_at || 0) - (a.opened_at || a.updated_at || 0),
    opened_asc: (a, b) => (a.opened_at || a.updated_at || 0) - (b.opened_at || b.updated_at || 0),
    title_asc: (a, b) => (a.title || "").localeCompare(b.title || "", "ru"),
    title_desc: (a, b) => (b.title || "").localeCompare(a.title || "", "ru"),
    author_asc: (a, b) => (a.author || "").localeCompare(b.author || "", "ru"),
  }[state.sort] || ((a, b) => (b.added_at || 0) - (a.added_at || 0));
  return list.sort(cmp);
}

async function coverUrl(book) {
  if (state.covers[book.document_id]) return state.covers[book.document_id];
  if (!book.has_cover) return "";
  try {
    const res = await api("/v1/books/" + encodeURIComponent(book.document_id) + "/cover", { headers: authHeaders() });
    const url = URL.createObjectURL(await res.blob());
    state.covers[book.document_id] = url;
    return url;
  } catch (err) {
    return "";
  }
}

function bookCard(book) {
  const card = document.createElement("article");
  card.className = "book-card";
  card.innerHTML = `
    <div class="cover-wrap">
      <div class="cover-fallback"></div>
      <span class="badge"></span>
      <span class="fmt"></span>
      <div class="hover">
        <div class="hover-tools top"><button type="button" class="chip fav">♡</button></div>
        <button type="button" class="read-pill">Читать</button>
        <div class="hover-tools bottom">
          <button type="button" class="chip del">🗑</button>
          <button type="button" class="chip info">i</button>
        </div>
      </div>
    </div>
    <h3></h3>
    <p></p>`;
  card.querySelector(".cover-fallback").textContent = book.title || book.filename;
  card.querySelector(".badge").textContent = pct(book.percentage);
  card.querySelector(".fmt").textContent = (book.format || "").toUpperCase();
  card.querySelector("h3").textContent = book.title || book.filename;
  card.querySelector("p").textContent = book.author || "автор неизвестен";
  card.querySelector(".fav").textContent = book.favorite ? "♥" : "♡";
  coverUrl(book).then((url) => {
    if (!url) return;
    const img = document.createElement("img");
    img.src = url;
    img.alt = book.title || "";
    card.querySelector(".cover-fallback").replaceWith(img);
  });
  card.querySelector(".read-pill").onclick = (ev) => { ev.stopPropagation(); openReader(book); };
  card.querySelector(".info").onclick = (ev) => { ev.stopPropagation(); go("/book/" + book.document_id); };
  card.querySelector(".fav").onclick = async (ev) => {
    ev.stopPropagation();
    await api("/v1/books/" + encodeURIComponent(book.document_id) + "/favorite", {
      method: "POST",
      headers: authHeaders({ "Content-Type": "application/json" }),
      body: JSON.stringify({ favorite: !book.favorite }),
    });
    await refresh();
  };
  card.querySelector(".del").onclick = async (ev) => {
    ev.stopPropagation();
    if (!confirm("Удалить книгу с сервера?")) return;
    await api("/v1/books/" + encodeURIComponent(book.document_id), { method: "DELETE", headers: authHeaders() });
    await refresh();
  };
  card.onclick = () => go("/book/" + book.document_id);
  return card;
}

function activityTime(book) {
  return Math.max(book.opened_at || 0, book.updated_at || 0);
}

function renderHome() {
  const recent = state.books
    .filter((b) => activityTime(b) > 0 || (b.percentage || 0) > 0)
    .sort((a, b) => activityTime(b) - activityTime(a))
    .slice(0, 6);
  const added = state.books.slice().sort((a, b) => (b.added_at || 0) - (a.added_at || 0)).slice(0, 12);
  const recentRow = document.getElementById("recent-row");
  const homeGrid = document.getElementById("home-grid");
  recentRow.innerHTML = "";
  homeGrid.innerHTML = "";
  recent.forEach((b) => recentRow.appendChild(bookCard(b)));
  added.forEach((b) => homeGrid.appendChild(bookCard(b)));
  const read = state.books.filter((b) => (b.percentage || 0) >= 0.99).length;
  const monthAgo = Date.now() / 1000 - 30 * 86400;
  document.getElementById("stats-read").textContent = String(read);
  document.getElementById("stats-total").textContent = String(state.books.length);
  document.getElementById("stats-month").textContent =
    "Сейчас читаю: " + state.books.filter((b) => (b.percentage || 0) > 0 && (b.percentage || 0) < 0.99).length +
    " · Новых за месяц: " + state.books.filter((b) => (b.added_at || 0) >= monthAgo).length;
}

function renderBooks() {
  const list = filteredBooks();
  const grid = document.getElementById("books-grid");
  grid.innerHTML = "";
  list.forEach((b) => grid.appendChild(bookCard(b)));
  document.getElementById("tab-all").textContent = String(state.books.length);
  document.getElementById("tab-fav").textContent = String(state.books.filter((b) => b.favorite).length);
  document.getElementById("tab-done").textContent = String(state.books.filter((b) => isFinished(b)).length);
  const labels = {
    added_desc: "Сначала новые", added_asc: "Сначала старые",
    opened_desc: "Недавно открытые", opened_asc: "Давно открытые",
    title_asc: "Название А-Я", title_desc: "Название Я-А", author_asc: "Автор А-Я",
  };
  document.getElementById("sort-label").textContent = labels[state.sort] || "";
}

async function renderDetail(docId) {
  const book = state.books.find((b) => b.document_id === docId);
  if (!book) return go("/books");
  state.detail = book;
  document.getElementById("crumb-title").textContent = book.title || book.filename;
  document.getElementById("detail-title").textContent = book.title || book.filename;
  document.getElementById("detail-author").textContent = book.author || "автор неизвестен";
  document.getElementById("detail-format").textContent = book.format || "—";
  document.getElementById("detail-series").textContent = book.series || "—";
  document.getElementById("detail-lang").textContent = langName(book.lang);
  document.getElementById("detail-size").textContent = formatSize(book.size);
  document.getElementById("detail-added").textContent = formatDate(book.added_at);
  document.getElementById("detail-genre").textContent = book.genre || "—";
  document.getElementById("detail-pct").textContent = pct(book.percentage);
  document.getElementById("detail-fav").textContent = book.favorite ? "Убрать из избранного" : "Добавить в избранное";
  document.getElementById("detail-done").textContent = isFinished(book) ? "Прочитана" : "Прочитанная";
  const img = document.getElementById("detail-cover");
  const fallback = document.getElementById("detail-fallback");
  fallback.textContent = book.title || book.filename;
  const url = await coverUrl(book);
  if (url) {
    img.src = url;
    img.alt = book.title || "";
    img.hidden = false;
    fallback.hidden = true;
  } else {
    img.removeAttribute("src");
    img.hidden = true;
    fallback.hidden = false;
  }
}

function showView(name) {
  document.getElementById("view-home").hidden = name !== "home";
  document.getElementById("view-books").hidden = name !== "books";
  document.getElementById("view-book").hidden = name !== "book";
  document.querySelectorAll(".rail-btn").forEach((btn) => {
    btn.classList.toggle("active", (name === "home" && btn.dataset.go === "/") || (name !== "home" && btn.dataset.go === "/books"));
  });
}

async function refresh() {
  await loadBooks();
  route();
}

function setMenu(open) {
  document.getElementById("menu-panel").hidden = !open;
  document.getElementById("menu-backdrop").hidden = !open;
  document.getElementById("menu-btn").setAttribute("aria-expanded", open ? "true" : "false");
}
function setTab(tab) {
  state.tab = tab;
  document.querySelectorAll(".tab").forEach((item) => item.classList.toggle("active", item.dataset.tab === tab));
}
function go(path) {
  setMenu(false);
  history.pushState({}, "", path);
  route();
}

function route() {
  const path = location.pathname;
  if (path.startsWith("/book/")) {
    showView("book");
    renderDetail(decodeURIComponent(path.slice(6)));
    return;
  }
  if (path.startsWith("/books")) {
    showView("books");
    renderBooks();
    return;
  }
  showView("home");
  renderHome();
}

function showLogin(on) {
  document.getElementById("login").hidden = !on;
  document.getElementById("app").hidden = on;
}

async function uploadFiles(files) {
  for (const file of files) {
    const buf = await file.arrayBuffer();
    await api("/v1/books", {
      method: "PUT",
      headers: authHeaders({
        "Content-Type": "application/octet-stream",
        "X-Filename": encodeURIComponent(file.name),
      }),
      body: buf,
    });
  }
  await refresh();
}

function unescapeXml(s) {
  return s.replace(/&lt;/g, "<").replace(/&gt;/g, ">").replace(/&quot;/g, '"')
    .replace(/&apos;/g, "'").replace(/&nbsp;/g, " ").replace(/&#160;/g, " ").replace(/&amp;/g, "&");
}
function fb2Text(xml) {
  const cleaned = xml.replace(/<binary\b[\s\S]*?<\/binary>/gi, "");
  const bodies = [...cleaned.matchAll(/<body\b[^>]*>([\s\S]*?)<\/body>/gi)].map((m) => m[1]);
  let inner = bodies.length ? bodies.join("\n") : cleaned;
  inner = inner.replace(/<\/(p|v|subtitle|text-author|title|section)>/gi, "\n").replace(/<[^>]+>/g, "");
  inner = unescapeXml(inner);
  return inner.split("\n").map((line) => line.replace(/\u00a0/g, " ").trim()).filter(Boolean).join("\n");
}
function pageContentBox() {
  const pageEl = document.getElementById("page");
  const cs = getComputedStyle(pageEl);
  const padX = parseFloat(cs.paddingLeft) + parseFloat(cs.paddingRight);
  const padY = parseFloat(cs.paddingTop) + parseFloat(cs.paddingBottom);
  return {
    width: Math.max(40, pageEl.clientWidth - padX),
    height: Math.max(40, pageEl.clientHeight - padY),
    font: cs.font,
    lineHeight: cs.lineHeight,
  };
}
function paginate(text) {
  const box = pageContentBox();
  const probe = document.createElement("div");
  probe.style.cssText = [
    "position:absolute",
    "visibility:hidden",
    "left:-99999px",
    "top:0",
    "box-sizing:content-box",
    "overflow:hidden",
    "white-space:pre-wrap",
    "padding:0",
    "margin:0",
    "border:0",
    "width:" + box.width + "px",
    "height:" + box.height + "px",
    "font:" + box.font,
    "line-height:" + box.lineHeight,
  ].join(";");
  document.body.appendChild(probe);
  const fits = (chunk) => {
    probe.textContent = chunk;
    return probe.scrollHeight <= probe.clientHeight + 1;
  };
  const out = [];
  let start = 0;
  while (start < text.length) {
    while (start < text.length && /\s/.test(text[start])) start += 1;
    if (start >= text.length) break;
    let lo = start + 1;
    let hi = Math.min(text.length, start + 64);
    while (hi < text.length && fits(text.slice(start, hi))) {
      lo = hi + 1;
      hi = Math.min(text.length, start + (hi - start) * 2);
    }
    let best = Math.min(lo, text.length);
    while (lo <= hi) {
      const mid = (lo + hi) >> 1;
      if (fits(text.slice(start, mid))) {
        best = mid;
        lo = mid + 1;
      } else hi = mid - 1;
    }
    let end = best;
    if (end < text.length) {
      const slice = text.slice(start, end);
      const cut = Math.max(slice.lastIndexOf(" "), slice.lastIndexOf("\n"));
      if (cut > 0) end = start + cut;
    }
    if (end <= start) end = Math.min(text.length, start + 1);
    const chunk = text.slice(start, end).replace(/\s+$/, "");
    if (chunk) out.push(chunk);
    start = end;
  }
  if (!out.length) out.push("");
  probe.remove();
  return out;
}
function repaginate() {
  if (!state.text || document.getElementById("reader").hidden) return;
  const percentage = currentPercentage();
  state.pages = paginate(state.text);
  jumpToPercentage(percentage);
}
function currentPercentage() {
  if (!state.pages.length) return 0;
  if (state.pages.length <= 1) return 1;
  return state.page / (state.pages.length - 1);
}
function atLastPage() {
  return state.pages.length > 0 && state.page >= state.pages.length - 1;
}
function renderDoneButton() {
  const btn = document.getElementById("read-done");
  if (btn) btn.textContent = state.finished ? "Прочитана" : "Прочитанная";
}
function renderPage() {
  document.getElementById("page").textContent = state.pages[state.page] || "";
  document.getElementById("read-pos").textContent = (state.page + 1) + " / " + state.pages.length + " · " + pct(currentPercentage());
  renderDoneButton();
}
async function markFinished() {
  if (!state.current) return;
  state.finished = true;
  state.page = Math.max(0, state.pages.length - 1);
  renderPage();
  await pushProgress();
  if (state.current) state.current.finished = true;
  if (state.detail && state.detail.document_id === state.current.document_id) state.detail.finished = true;
}
async function pushProgress() {
  if (!state.current) return;
  if (atLastPage()) state.finished = true;
  const percentage = state.finished && atLastPage() ? 1 : currentPercentage();
  const updatedAt = Math.floor(Date.now() / 1000);
  store.setLocalPct(state.current.document_id, percentage, updatedAt);
  renderDoneButton();
  try {
    await api("/v1/sync/progress", {
      method: "POST",
      headers: authHeaders({ "Content-Type": "application/json" }),
      body: JSON.stringify({
        document_id: state.current.document_id,
        percentage,
        progress: "pct:" + percentage.toFixed(6),
        device: "web",
        device_id: "web",
        updated_at: updatedAt,
        finished: state.finished,
      }),
    });
  } catch (err) { console.warn(err); }
}
function goPage(delta) {
  const next = state.page + delta;
  if (next < 0 || next >= state.pages.length) return;
  state.page = next;
  renderPage();
  clearTimeout(state.pushTimer);
  state.pushTimer = setTimeout(pushProgress, 700);
}
function jumpToPercentage(value) {
  state.page = state.pages.length <= 1 ? 0 : Math.max(0, Math.min(state.pages.length - 1, Math.round(value * (state.pages.length - 1))));
  renderPage();
}

async function openReader(book) {
  state.current = book;
  document.getElementById("read-title").textContent = book.title || book.filename;
  document.getElementById("read-author").textContent = book.author || "";
  document.getElementById("reader").hidden = false;
  document.getElementById("page").textContent = "Загрузка…";
  const name = (book.filename || "").toLowerCase();
  const fb2 = name.endsWith(".fb2") || name.endsWith(".fb2.zip") || name.endsWith(".xml");
  const path = fb2
    ? "/v1/books/" + encodeURIComponent(book.document_id) + "/fb2"
    : "/v1/books/" + encodeURIComponent(book.document_id);
  const res = await api(path, { headers: authHeaders() });
  const buf = await res.arrayBuffer();
  let text = "Этот формат пока не открывается в браузере.";
  if (fb2) text = fb2Text(new TextDecoder("utf-8").decode(buf));
  else if (name.endsWith(".txt")) text = new TextDecoder("utf-8").decode(buf);
  state.text = text;
  state.pages = paginate(text);
  const local = store.localPct(book.document_id);
  let remote = null;
  try { remote = await api("/v1/sync/progress/" + encodeURIComponent(book.document_id), { headers: authHeaders() }); } catch (e) { remote = null; }
  state.finished = isFinished(book) || !!(remote && remote.finished);
  const localPct = local ? local.percentage : 0;
  const localAt = local ? local.updatedAt : 0;
  if (remote && remote.updated_at > localAt && Math.abs((remote.percentage || 0) - localPct) > 0.01) {
    document.getElementById("resume-text").textContent =
      "На устройстве «" + (remote.device || "другом") + "» вы остановились на " + pct(remote.percentage) + ". Продолжить там?";
    document.getElementById("resume").hidden = false;
    const choose = (takeRemote) => {
      document.getElementById("resume").hidden = true;
      jumpToPercentage(takeRemote ? remote.percentage : localPct);
      if (atLastPage()) {
        state.finished = true;
        pushProgress();
      }
    };
    document.getElementById("resume-yes").onclick = () => choose(true);
    document.getElementById("resume-no").onclick = () => choose(false);
  } else {
    jumpToPercentage(remote && remote.updated_at >= localAt ? remote.percentage : localPct);
    if (atLastPage()) {
      state.finished = true;
      pushProgress();
    }
  }
}

document.getElementById("login-form").addEventListener("submit", async (ev) => {
  ev.preventDefault();
  const err = document.getElementById("login-error");
  err.hidden = true;
  try {
    await login(document.getElementById("login-user").value.trim(), document.getElementById("login-pass").value);
    showLogin(false);
    await loadBooks();
    route();
  } catch (e) {
    err.hidden = false;
    err.textContent = "Не удалось войти";
  }
});
document.getElementById("logout").onclick = () => { store.clear(); showLogin(true); };
document.getElementById("upload").onchange = async (ev) => {
  const files = Array.from(ev.target.files || []);
  ev.target.value = "";
  if (files.length) await uploadFiles(files);
};
function applySearch(value) {
  state.query = value || "";
  if (state.query.trim() && !location.pathname.startsWith("/books")) {
    go("/books");
    return;
  }
  route();
}
document.getElementById("search").oninput = (ev) => applySearch(ev.target.value);
document.getElementById("search").onkeydown = (ev) => {
  if (ev.key === "Enter") {
    ev.preventDefault();
    applySearch(ev.target.value);
  }
};
document.getElementById("menu-btn").onclick = () => {
  setMenu(document.getElementById("menu-panel").hidden);
};
document.getElementById("menu-close").onclick = () => setMenu(false);
document.getElementById("menu-backdrop").onclick = () => setMenu(false);
document.querySelectorAll("[data-go]").forEach((el) => {
  el.addEventListener("click", (ev) => {
    ev.preventDefault();
    if (el.dataset.tab) setTab(el.dataset.tab);
    go(el.dataset.go);
  });
});
document.querySelectorAll(".tab").forEach((tab) => {
  tab.onclick = () => {
    setTab(tab.dataset.tab);
    renderBooks();
  };
});
document.getElementById("sort-open").onclick = () => { document.getElementById("sort-panel").hidden = false; };
document.getElementById("sort-close").onclick = () => { document.getElementById("sort-panel").hidden = true; };
document.querySelectorAll('input[name="sort"]').forEach((input) => {
  input.checked = input.value === state.sort;
  input.onchange = () => {
    state.sort = input.value;
    localStorage.setItem("pt_sort", state.sort);
    document.getElementById("sort-panel").hidden = true;
    renderBooks();
  };
});
document.getElementById("detail-read").onclick = () => state.detail && openReader(state.detail);
document.getElementById("detail-download").onclick = async () => {
  if (!state.detail) return;
  const res = await api("/v1/books/" + encodeURIComponent(state.detail.document_id), { headers: authHeaders() });
  const blob = await res.blob();
  const a = document.createElement("a");
  a.href = URL.createObjectURL(blob);
  a.download = state.detail.filename || "book.fb2";
  a.click();
};
document.getElementById("detail-fav").onclick = async () => {
  if (!state.detail) return;
  await api("/v1/books/" + encodeURIComponent(state.detail.document_id) + "/favorite", {
    method: "POST", headers: authHeaders({ "Content-Type": "application/json" }),
    body: JSON.stringify({ favorite: !state.detail.favorite }),
  });
  await refresh();
};
document.getElementById("detail-done").onclick = async () => {
  if (!state.detail) return;
  await api("/v1/sync/progress", {
    method: "POST", headers: authHeaders({ "Content-Type": "application/json" }),
    body: JSON.stringify({
      document_id: state.detail.document_id, percentage: 1, progress: "pct:1.000000",
      device: "web", device_id: "web", updated_at: Math.floor(Date.now() / 1000),
      finished: true,
    }),
  });
  await refresh();
};
document.getElementById("read-done").onclick = () => { markFinished(); };
document.getElementById("detail-delete").onclick = async () => {
  if (!state.detail || !confirm("Удалить книгу с сервера?")) return;
  await api("/v1/books/" + encodeURIComponent(state.detail.document_id), { method: "DELETE", headers: authHeaders() });
  go("/books");
  await refresh();
};
document.getElementById("back").onclick = async () => {
  hideReaderMenu();
  await pushProgress();
  document.getElementById("reader").hidden = true;
  state.current = null;
  await refresh();
};
document.getElementById("prev").onclick = () => goPage(-1);
document.getElementById("next").onclick = () => goPage(1);
const READ_WIDTHS = [50, 60, 70, 80, 90];
function currentReadWidth() {
  const saved = Number(localStorage.getItem("pt_read_width") || 70);
  return READ_WIDTHS.includes(saved) ? saved : 70;
}
function applyReadWidth(width) {
  const value = READ_WIDTHS.includes(width) ? width : 70;
  document.documentElement.style.setProperty("--read-width", value + "%");
  localStorage.setItem("pt_read_width", String(value));
  document.querySelectorAll("[data-reader-width]").forEach((btn) => {
    btn.classList.toggle("active", Number(btn.dataset.readerWidth) === value);
  });
  repaginate();
}
applyReadWidth(currentReadWidth());
function hideReaderMenu() {
  document.getElementById("reader-menu").hidden = true;
}
function showReaderMenu(x, y) {
  const menu = document.getElementById("reader-menu");
  const selected = String(window.getSelection() || "");
  menu.querySelector('[data-reader-act="copy"]').disabled = !selected.trim();
  applyReadWidth(currentReadWidth());
  menu.hidden = false;
  const left = Math.min(x, window.innerWidth - menu.offsetWidth - 8);
  const top = Math.min(y, window.innerHeight - menu.offsetHeight - 8);
  menu.style.left = Math.max(8, left) + "px";
  menu.style.top = Math.max(8, top) + "px";
}
document.getElementById("page-stage").addEventListener("contextmenu", (ev) => {
  ev.preventDefault();
  showReaderMenu(ev.clientX, ev.clientY);
});
document.getElementById("reader-menu").onclick = async (ev) => {
  const widthBtn = ev.target.closest("[data-reader-width]");
  if (widthBtn) {
    applyReadWidth(Number(widthBtn.dataset.readerWidth));
    hideReaderMenu();
    return;
  }
  const act = ev.target.dataset.readerAct;
  if (!act) return;
  if (act === "copy") {
    const selected = String(window.getSelection() || "");
    if (selected.trim()) await navigator.clipboard.writeText(selected);
  } else if (act === "prev") goPage(-1);
  else if (act === "next") goPage(1);
  else if (act === "done") await markFinished();
  else if (act === "library") document.getElementById("back").click();
  hideReaderMenu();
};
document.addEventListener("click", (ev) => {
  if (!ev.target.closest("#reader-menu")) hideReaderMenu();
});
window.addEventListener("keydown", (ev) => {
  if (document.getElementById("reader").hidden) return;
  if (ev.key === "ArrowRight" || ev.key === " " || ev.key === "PageDown") { ev.preventDefault(); goPage(1); }
  else if (ev.key === "ArrowLeft" || ev.key === "PageUp") { ev.preventDefault(); goPage(-1); }
  else if (ev.key === "Escape") {
    if (!document.getElementById("reader-menu").hidden) {
      ev.preventDefault();
      hideReaderMenu();
      return;
    }
    document.getElementById("back").click();
  }
});
window.addEventListener("keydown", (ev) => {
  if (ev.key === "Escape" && !document.getElementById("menu-panel").hidden) setMenu(false);
});
window.addEventListener("popstate", route);
window.addEventListener("pagehide", () => { pushProgress(); });
window.addEventListener("resize", () => { clearTimeout(state.resizeTimer); state.resizeTimer = setTimeout(repaginate, 150); });

if (store.user && store.token) {
  showLogin(false);
  loadBooks().then(route).catch(() => { store.clear(); showLogin(true); });
} else {
  showLogin(true);
}
