// @ts-check
// The Notes page's script: talks to the OkayScript back end (../server.okay) over its JSON API. Plain JavaScript that
// the browser runs as it is, type-checked as TypeScript (`// @ts-check`) against contract.d.ts, the declarations the
// back end writes from its own message types (`server contract`), so a message shape is defined once, in OkayScript.
// No library, no build step. Text from the server is put on the page with textContent, never as HTML.

/** @typedef {import('./contract').Note} Note */
/** @typedef {import('./contract').NoteInput} NoteInput */
/** @typedef {import('./contract').NoteList} NoteList */
/** @typedef {import('./contract').ApiError} ApiError */

const list = /** @type {HTMLUListElement} */ (document.getElementById('notes'));
const form = /** @type {HTMLFormElement} */ (document.getElementById('add'));
const title = /** @type {HTMLInputElement} */ (document.getElementById('title'));
const text = /** @type {HTMLTextAreaElement} */ (document.getElementById('text'));
const token = /** @type {HTMLInputElement} */ (document.getElementById('token'));
const status = /** @type {HTMLParagraphElement} */ (document.getElementById('status'));

/**
 * One API call; the answer's JSON, or an error with the server's reason.
 * @param {string} method
 * @param {string} path
 * @param {NoteInput} [body]
 * @returns {Promise<any>}
 */
async function api(method, path, body) {
  /** @type {Record<string, string>} */
  const headers = {};
  if (body) headers['Content-Type'] = 'application/json';
  if (token.value) headers['Authorization'] = 'Bearer ' + token.value;
  const r = await fetch(path, { method, headers, body: body ? JSON.stringify(body) : undefined });
  if (r.status === 204) return null;
  const data = await r.json();
  if (!r.ok) throw new Error(/** @type {ApiError} */ (data).error || r.statusText);
  return data;
}

/** @param {Note} n */
function row(n) {
  const li = document.createElement('li');
  if (n.done) li.className = 'done';
  const box = document.createElement('input');
  box.type = 'checkbox';
  box.checked = n.done;
  box.addEventListener('change', () => save({ title: n.title, text: n.text, done: box.checked }, n.id));
  const body = document.createElement('div');
  const h = document.createElement('h2');
  h.textContent = n.title;
  const p = document.createElement('p');
  p.textContent = n.text;
  body.append(h, p);
  const del = document.createElement('button');
  del.textContent = 'Delete';
  del.addEventListener('click', () => remove(n.id));
  li.append(box, body, del);
  return li;
}

async function load() {
  try {
    /** @type {NoteList} */
    const all = await api('GET', '/api/notes');
    list.replaceChildren(...all.notes.map(row));
    status.textContent = '';
  } catch (e) {
    status.textContent = String(e);
  }
}

/** @param {NoteInput} input @param {number} [id] */
async function save(input, id) {
  try {
    await api(id === undefined ? 'POST' : 'PUT', id === undefined ? '/api/notes' : '/api/notes/' + id, input);
    await load();
  } catch (e) {
    status.textContent = String(e);
  }
}

/** @param {number} id */
async function remove(id) {
  try {
    await api('DELETE', '/api/notes/' + id);
    await load();
  } catch (e) {
    status.textContent = String(e);
  }
}

form.addEventListener('submit', async (ev) => {
  ev.preventDefault();
  await save({ title: title.value, text: text.value, done: false });
  if (!status.textContent) form.reset();
});

load();
