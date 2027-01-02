import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { types } from 'node:util';
import vm from 'node:vm';
import { fileURLToPath } from 'node:url';

const __filename = fileURLToPath(import.meta.url);
const __dirname = path.dirname(__filename);
const htmlPath = process.argv[2]
    ? path.resolve(process.argv[2])
    : path.resolve(__dirname, '..', 'index.html');
const fixturePath = path.resolve(__dirname, 'fixtures', 'http_api_contract_vectors.json');

const rawHtml = fs.readFileSync(htmlPath, 'utf8');
const fixture = JSON.parse(fs.readFileSync(fixturePath, 'utf8'));

function decodeHtmlEntities(str) {
    return str
        .replaceAll('&lt;', '<')
        .replaceAll('&gt;', '>')
        .replaceAll('&quot;', '"')
        .replaceAll('&#39;', "'")
        .replaceAll('&amp;', '&');
}

function extractScriptDisplay(html) {
    const match = /<pre\b[^>]*\bid="script-display"[^>]*>([\s\S]*?)<\/pre>/i.exec(html);
    assert.ok(match, 'Expected <pre id="script-display"> in index.html');
    return decodeHtmlEntities(match[1]);
}

function extractPageScript(html) {
    const match = /<script\b[^>]*>([\s\S]*?)<\/script>/i.exec(html);
    assert.ok(match, 'Expected inline <script> block in index.html');
    return match[1];
}

// 1. Verify {{APP_PORT}} substitution matches mainFrame.cpp:L2575 and no real token is injected
{
    assert.ok(rawHtml.includes('{{APP_PORT}}'), 'index.html must contain {{APP_PORT}} placeholder');
    assert.ok(
        rawHtml.includes(fixture.tokenPlaceholder),
        'index.html must use the token placeholder instead of a real token'
    );
    assert.ok(
        !rawHtml.includes(fixture.validToken),
        'index.html must not contain a hardcoded real API token'
    );

    const renderedHtml = rawHtml.replaceAll('{{APP_PORT}}', String(fixture.customPort));
    assert.ok(!renderedHtml.includes('{{APP_PORT}}'), 'All {{APP_PORT}} placeholders must be replaced');

    const renderedUserscript = extractScriptDisplay(renderedHtml);
    assert.ok(
        renderedUserscript.includes(`const SERVER_URL = 'http://127.0.0.1:${fixture.customPort}/api';`),
        'Userscript SERVER_URL must reflect substituted {{APP_PORT}}'
    );
    assert.ok(
        renderedUserscript.includes(`const API_TOKEN = '${fixture.tokenPlaceholder}';`),
        'Unauthenticated GET / must preserve API_TOKEN placeholder'
    );
}

// 2. Verify TOKEN_PATTERN and applyUserToken() in index.html against shared tokenValidation vectors
{
    const renderedHtml = rawHtml.replaceAll('{{APP_PORT}}', String(fixture.customPort));
    const userscriptTemplate = extractScriptDisplay(renderedHtml);
    const pageScript = extractPageScript(renderedHtml);

    const elements = {
        'script-display': { textContent: userscriptTemplate },
        'token-input': {
            value: '',
            attrs: new Map(),
            setAttribute(k, v) { this.attrs.set(k, String(v)); },
            removeAttribute(k) { this.attrs.delete(k); },
            getAttribute(k) { return this.attrs.get(k) ?? null; },
        },
        'token-hint': { className: '', innerHTML: '', textContent: '' },
    };

    const pageCtx = vm.createContext({
        document: {
            getElementById(id) {
                return elements[id] ?? null;
            },
        },
        clearTimeout,
        setTimeout,
        navigator: { clipboard: { writeText: async () => {} } },
    });

    vm.runInContext(
        `${pageScript}\n;globalThis.__exported = { TOKEN_PATTERN, TOKEN_PLACEHOLDER, applyUserToken };`,
        pageCtx
    );

    const { TOKEN_PATTERN, TOKEN_PLACEHOLDER, applyUserToken } = pageCtx.__exported;
    assert.equal(TOKEN_PLACEHOLDER, fixture.tokenPlaceholder);
    assert.ok(types.isRegExp(TOKEN_PATTERN), 'TOKEN_PATTERN must be a RegExp');

    for (const vec of fixture.tokenValidation) {
        assert.equal(
            TOKEN_PATTERN.test(vec.token),
            vec.valid,
            `TOKEN_PATTERN mismatch for vector "${vec.name}" (${JSON.stringify(vec.token)})`
        );
    }

    // Exercise applyUserToken() with empty, invalid, and valid tokens
    elements['token-input'].value = '';
    applyUserToken();
    assert.equal(elements['token-input'].getAttribute('aria-invalid'), null);
    assert.equal(elements['script-display'].textContent, userscriptTemplate);

    elements['token-input'].value = 'bad token!';
    applyUserToken();
    assert.equal(elements['token-input'].getAttribute('aria-invalid'), 'true');
    assert.equal(elements['script-display'].textContent, userscriptTemplate);

    elements['token-input'].value = `  ${fixture.validToken}  `;
    applyUserToken();
    assert.equal(elements['token-input'].getAttribute('aria-invalid'), null);
    assert.ok(
        elements['script-display'].textContent.includes(`const API_TOKEN = '${fixture.validToken}';`),
        'Valid token must replace TOKEN_PLACEHOLDER in userscript'
    );
}

// Lightweight mock DOM sufficient to execute the live userscript from index.html
function createMockElement(tagName = 'div') {
    const el = {
        tagName: tagName.toUpperCase(),
        id: '',
        value: '',
        innerText: '',
        textContent: '',
        style: {},
        dataset: {},
        attributes: new Map(),
        children: [],
        listeners: new Map(),
        onclick: null,
        offsetWidth: 44,
        offsetHeight: 44,
        offsetLeft: 0,
        offsetTop: 0,
        _byId: new Map(),
        _byClass: new Map(),
        setAttribute(k, v) { this.attributes.set(k, String(v)); },
        removeAttribute(k) { this.attributes.delete(k); },
        getAttribute(k) { return this.attributes.get(k) ?? null; },
        appendChild(child) {
            this.children.push(child);
            return child;
        },
        attachShadow() {
            const shadow = createMockElement('shadow-root');
            this.shadowRoot = shadow;
            return shadow;
        },
        addEventListener(type, fn) {
            if (!this.listeners.has(type)) this.listeners.set(type, []);
            this.listeners.get(type).push(fn);
        },
        removeEventListener(type, fn) {
            const list = this.listeners.get(type);
            if (!list) return;
            const idx = list.indexOf(fn);
            if (idx >= 0) list.splice(idx, 1);
        },
        dispatch(type, event = {}) {
            if (type === 'click' && typeof this.onclick === 'function') {
                this.onclick(event);
            }
            for (const fn of this.listeners.get(type) ?? []) {
                fn(event);
            }
        },
        querySelector(selector) {
            if (selector.startsWith('#')) {
                return this._byId.get(selector.slice(1)) ?? null;
            }
            if (selector.startsWith('.')) {
                return (this._byClass.get(selector.slice(1)) ?? [])[0] ?? null;
            }
            return null;
        },
        querySelectorAll(selector) {
            if (selector.startsWith('.')) {
                return this._byClass.get(selector.slice(1)) ?? [];
            }
            return [];
        },
        focus() {},
        remove() {},
        getBoundingClientRect() {
            return { left: this.offsetLeft, top: this.offsetTop, width: this.offsetWidth, height: this.offsetHeight };
        },
    };

    Object.defineProperty(el, 'innerHTML', {
        get() { return this._innerHTML ?? ''; },
        set(htmlStr) {
            this._innerHTML = String(htmlStr);
            this._byId.clear();
            this._byClass.clear();
            const tagRe = /<([a-z0-9-]+)\b([^>]*)>/gi;
            let m;
            while ((m = tagRe.exec(this._innerHTML)) !== null) {
                const child = createMockElement(m[1]);
                const attrs = m[2];
                const idMatch = /\bid="([^"]+)"/i.exec(attrs);
                if (idMatch) {
                    child.id = idMatch[1];
                    this._byId.set(child.id, child);
                }
                const classMatch = /\bclass="([^"]+)"/i.exec(attrs);
                if (classMatch) {
                    for (const cls of classMatch[1].split(/\s+/).filter(Boolean)) {
                        if (!this._byClass.has(cls)) this._byClass.set(cls, []);
                        this._byClass.get(cls).push(child);
                    }
                }
                const cornerMatch = /\bdata-corner="([^"]+)"/i.exec(attrs);
                if (cornerMatch) {
                    child.dataset.corner = cornerMatch[1];
                }
            }
        },
    });

    return el;
}

async function flushMicrotasks() {
    for (let i = 0; i < 6; i++) {
        await Promise.resolve();
    }
}

async function runUserscriptScenario({ port, token, pageUrl, pageTitle, selectedText, responder }) {
    const renderedHtml = rawHtml.replaceAll('{{APP_PORT}}', String(port));
    const userscript = extractScriptDisplay(renderedHtml)
        .replaceAll(fixture.tokenPlaceholder, token);

    const bodyChildren = [];
    const requests = [];

    const mockDocument = {
        title: pageTitle,
        body: {
            appendChild(el) {
                bodyChildren.push(el);
                return el;
            },
        },
        createElement(tag) {
            return createMockElement(tag);
        },
        addEventListener() {},
        removeEventListener() {},
    };

    const mockWindow = {
        innerWidth: 1280,
        innerHeight: 800,
        addEventListener() {},
        removeEventListener() {},
        getSelection() {
            return { toString: () => selectedText };
        },
    };

    const sandbox = vm.createContext({
        document: mockDocument,
        window: mockWindow,
        location: { href: pageUrl },
        URLSearchParams,
        setTimeout,
        clearTimeout,
        GM_xmlhttpRequest(opts) {
            requests.push(opts);
            const outcome = responder(opts, requests.length);
            if (outcome && outcome.networkError) {
                Promise.resolve().then(() => opts.onerror(new Error('network error')));
            } else {
                Promise.resolve().then(() => opts.onload({
                    status: outcome.status,
                    responseText: typeof outcome.body === 'string'
                        ? outcome.body
                        : JSON.stringify(outcome.body),
                }));
            }
        },
    });

    vm.runInContext(userscript, sandbox);
    await flushMicrotasks();

    const container = bodyChildren[0] ?? null;
    const shadow = container ? container.shadowRoot : null;
    const ballWrap = shadow ? shadow.children.find((c) => c.id === 'ball-wrap') : null;
    const panel = shadow ? shadow.children.find((c) => c.id === 'panel') : null;

    return { bodyChildren, requests, container, ballWrap, panel };
}

// 3. Probe failure (401 Unauthorized) must NOT mount the companion UI
{
    const unauth = fixture.actions.unauthorized;
    const env = await runUserscriptScenario({
        port: fixture.customPort,
        token: fixture.validToken,
        pageUrl: 'https://example.com/article',
        pageTitle: 'Initial Page Title',
        selectedText: 'Initial Selection',
        responder: () => ({ status: unauth.statusCode, body: unauth.response }),
    });

    assert.equal(env.requests.length, 1);
    assert.equal(env.requests[0].method, 'POST');
    assert.equal(env.requests[0].url, `http://127.0.0.1:${fixture.customPort}/api`);
    assert.equal(env.requests[0].headers['X-Notepad-Token'], fixture.validToken);
    assert.equal(env.bodyChildren.length, 0, 'Userscript must not mount UI when startup probe returns 401');
}

// 4. Full userscript contract flow against golden responses:
//    probe -> get_by_url (200 ok, 200 non-ok, 404) -> save_by_url (200, 503)
//    -> append_to_note (200, 409, 503) -> 401 -> network error
{
    let nextResponse = {
        status: fixture.actions.probe.statusCode,
        body: fixture.actions.probe.response,
    };

    const env = await runUserscriptScenario({
        port: fixture.customPort,
        token: fixture.validToken,
        pageUrl: fixture.actions.get_by_url_ok.url,
        pageTitle: 'Initial Page Title',
        selectedText: 'Initial Selection',
        responder: () => nextResponse,
    });

    assert.equal(env.requests.length, 1);
    assert.equal(env.requests[0].method, 'POST');
    assert.equal(env.requests[0].url, `http://127.0.0.1:${fixture.customPort}/api`);
    assert.equal(env.requests[0].headers['X-Notepad-Token'], fixture.validToken);
    assert.equal(env.bodyChildren.length, 1, 'Userscript must mount UI after 200 online probe');

    const ball = env.ballWrap.querySelector('#ball');
    const tEl = env.panel.querySelector('#t');
    const nEl = env.panel.querySelector('#n');
    const sEl = env.panel.querySelector('#status');
    const getBtn = env.panel.querySelector('#get');
    const saveBtn = env.panel.querySelector('#save');
    const appBtn = env.panel.querySelector('#app');

    // Open panel via ball click
    ball.dispatch('click', { detail: 1 });
    assert.equal(tEl.value, 'Initial Page Title');
    assert.equal(nEl.value, 'Initial Selection');

    // 4a. get_by_url 200 "ok" populates title & content
    const getOk = fixture.actions.get_by_url_ok;
    nextResponse = { status: getOk.statusCode, body: getOk.response };
    getBtn.onclick();
    await flushMicrotasks();

    const getReq = env.requests.at(-1);
    assert.equal(getReq.method, 'POST');
    assert.equal(getReq.headers['X-Notepad-Token'], fixture.validToken);
    const getUrl = new URL(getReq.url);
    assert.equal(getUrl.origin, `http://127.0.0.1:${fixture.customPort}`);
    assert.equal(getUrl.pathname, '/api');
    assert.equal(getUrl.searchParams.get('action'), 'get_by_url');
    assert.equal(getUrl.searchParams.get('url'), fixture.actions.get_by_url_ok.url);
    assert.equal(tEl.value, getOk.response.title);
    assert.equal(nEl.value, getOk.response.content);
    assert.equal(sEl.innerText, 'ok');

    // 4b. get_by_url 200 with non-"ok" status (e.g. "success") must NOT overwrite fields
    tEl.value = 'Keep Title';
    nEl.value = 'Keep Content';
    nextResponse = {
        status: 200,
        body: { status: 'success', title: 'Should Not Apply', content: 'Should Not Apply' },
    };
    getBtn.onclick();
    await flushMicrotasks();
    assert.equal(tEl.value, 'Keep Title');
    assert.equal(nEl.value, 'Keep Content');
    assert.equal(sEl.innerText, 'success');

    // 4c. get_by_url 404 keeps fields and surfaces error message
    const get404 = fixture.actions.get_by_url_not_found;
    nextResponse = { status: get404.statusCode, body: get404.response };
    getBtn.onclick();
    await flushMicrotasks();
    assert.equal(tEl.value, 'Keep Title');
    assert.equal(nEl.value, 'Keep Content');
    assert.equal(sEl.innerText, get404.response.message);

    // 4d. save_by_url 200 "success"
    tEl.value = fixture.actions.save_by_url_success.title;
    nEl.value = fixture.actions.save_by_url_success.body;
    const saveOk = fixture.actions.save_by_url_success;
    nextResponse = { status: saveOk.statusCode, body: saveOk.response };
    saveBtn.onclick();
    await flushMicrotasks();

    const saveReq = env.requests.at(-1);
    const saveUrl = new URL(saveReq.url);
    assert.equal(saveUrl.searchParams.get('action'), 'save_by_url');
    assert.equal(saveUrl.searchParams.get('title'), saveOk.title);
    assert.equal(saveReq.data, saveOk.body);
    assert.equal(sEl.innerText, 'success');

    // 4e. save_by_url 503
    const save503 = fixture.actions.save_by_url_tree_unavailable;
    nextResponse = { status: save503.statusCode, body: save503.response };
    saveBtn.onclick();
    await flushMicrotasks();
    assert.equal(sEl.innerText, save503.response.message);

    // 4f. append_to_note 200 "success"
    tEl.value = fixture.actions.append_to_note_success.title;
    nEl.value = fixture.actions.append_to_note_success.body;
    const appOk = fixture.actions.append_to_note_success;
    nextResponse = { status: appOk.statusCode, body: appOk.response };
    appBtn.onclick();
    await flushMicrotasks();

    const appReq = env.requests.at(-1);
    const appUrl = new URL(appReq.url);
    assert.equal(appUrl.searchParams.get('action'), 'append_to_note');
    assert.equal(appUrl.searchParams.get('title'), appOk.title);
    assert.equal(appReq.data, appOk.body);
    assert.equal(sEl.innerText, 'success');

    // 4g. append_to_note 409 mismatch
    const app409 = fixture.actions.append_to_note_mismatch;
    nextResponse = { status: app409.statusCode, body: app409.response };
    appBtn.onclick();
    await flushMicrotasks();
    assert.equal(sEl.innerText, app409.response.message);

    // 4h. append_to_note 503 unavailable
    const app503 = fixture.actions.append_to_note_target_unavailable;
    nextResponse = { status: app503.statusCode, body: app503.response };
    appBtn.onclick();
    await flushMicrotasks();
    assert.equal(sEl.innerText, app503.response.message);

    // 4i. 401 Unauthorized during action
    const unauth = fixture.actions.unauthorized;
    nextResponse = { status: unauth.statusCode, body: unauth.response };
    saveBtn.onclick();
    await flushMicrotasks();
    assert.equal(sEl.innerText, unauth.response.message);

    // 4j. Network error
    nextResponse = { networkError: true };
    getBtn.onclick();
    await flushMicrotasks();
    assert.equal(sEl.innerText, '错误: 无法连接服务器');
}

console.log('All index.html HTTP contract tests passed.');
