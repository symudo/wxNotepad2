import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const __filename = fileURLToPath(import.meta.url);
const __dirname = path.dirname(__filename);
const htmlPath = process.argv[2]
    ? path.resolve(process.argv[2])
    : path.resolve(__dirname, '..', 'index.html');

const html = fs.readFileSync(htmlPath, 'utf8');

function decodeHtmlEntities(str) {
    return str
        .replaceAll('&lt;', '<')
        .replaceAll('&gt;', '>')
        .replaceAll('&quot;', '"')
        .replaceAll('&#39;', "'")
        .replaceAll('&amp;', '&');
}

function parseCssTokens(cssBlock) {
    const tokens = {};
    const re = /(--[a-zA-Z0-9-]+)\s*:\s*([^;]+);/g;
    let m;
    while ((m = re.exec(cssBlock)) !== null) {
        tokens[m[1]] = m[2].trim();
    }
    return tokens;
}

function parseCssColor(raw, tokens = {}, depth = 0) {
    const value = raw.trim().toLowerCase();
    const varMatch = /^var\(\s*(--[a-z0-9-]+)\s*(?:,\s*([^)]+))?\)$/i.exec(raw.trim());
    if (varMatch) {
        assert.ok(depth < 8, `Circular CSS variable reference: ${raw}`);
        const resolved = tokens[varMatch[1]] ?? varMatch[2];
        assert.ok(resolved, `Unresolved CSS variable: ${varMatch[1]}`);
        return parseCssColor(resolved, tokens, depth + 1);
    }
    if (value === 'white') return [255, 255, 255];
    if (value === 'black') return [0, 0, 0];

    const hex3 = /^#([0-9a-f]{3})$/i.exec(value);
    if (hex3) {
        const h = hex3[1];
        return [
            parseInt(h[0] + h[0], 16),
            parseInt(h[1] + h[1], 16),
            parseInt(h[2] + h[2], 16),
        ];
    }

    const hex6 = /^#([0-9a-f]{6})$/i.exec(value);
    if (hex6) {
        const h = hex6[1];
        return [
            parseInt(h.slice(0, 2), 16),
            parseInt(h.slice(2, 4), 16),
            parseInt(h.slice(4, 6), 16),
        ];
    }

    throw new Error(`Unsupported CSS color format: ${raw}`);
}

function srgbToLinear(channel) {
    const s = channel / 255;
    return s <= 0.04045 ? s / 12.92 : ((s + 0.055) / 1.055) ** 2.4;
}

function relativeLuminance([r, g, b]) {
    return 0.2126 * srgbToLinear(r) + 0.7152 * srgbToLinear(g) + 0.0722 * srgbToLinear(b);
}

function contrastRatio(colorA, colorB) {
    const l1 = relativeLuminance(colorA);
    const l2 = relativeLuminance(colorB);
    const lighter = Math.max(l1, l2);
    const darker = Math.min(l1, l2);
    return (lighter + 0.05) / (darker + 0.05);
}

function extractCssRule(cssText, selector) {
    const escaped = selector.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
    const re = new RegExp(`(?:^|\\})\\s*${escaped}\\s*\\{([^}]*)\\}`, 'm');
    const match = re.exec(cssText);
    assert.ok(match, `Expected CSS rule for selector "${selector}"`);
    return match[1];
}

function extractCssProperty(ruleBody, propName) {
    const re = new RegExp(`(?:^|;)\\s*${propName}\\s*:\\s*([^;]+)`, 'i');
    const match = re.exec(ruleBody);
    assert.ok(match, `Expected CSS property "${propName}" in rule: ${ruleBody}`);
    return match[1].trim();
}

// 1. Assert a <main> landmark wraps page content
const mainMatch = /<main\b[^>]*>([\s\S]*?)<\/main>/i.exec(html);
assert.ok(mainMatch, 'Expected a <main>...</main> landmark wrapping page content');
const mainContent = mainMatch[1];
assert.ok(mainContent.includes('<h1>'), 'Expected <main> to wrap the page <h1> heading');
assert.ok(mainContent.includes('id="script-display"'), 'Expected <main> to wrap the script card content');

// 2. Assert #toggle-btn attributes and toggleCode() updating aria-expanded
const toggleBtnMatch = /<button\b[^>]*\bid="toggle-btn"[^>]*>/i.exec(html);
assert.ok(toggleBtnMatch, 'Expected a <button> element with id="toggle-btn"');
const toggleBtnTag = toggleBtnMatch[0];
assert.match(toggleBtnTag, /\btype="button"/i, '#toggle-btn must have type="button"');
assert.match(toggleBtnTag, /\baria-expanded="false"/i, '#toggle-btn must have aria-expanded="false"');
assert.match(toggleBtnTag, /\baria-controls="script-display"/i, '#toggle-btn must have aria-controls="script-display"');

const toggleCodeMatch = /function\s+toggleCode\s*\(\s*\)\s*\{([\s\S]*?)\n\s*\}/m.exec(html);
assert.ok(toggleCodeMatch, 'Expected function toggleCode() in <script>');
assert.match(
    toggleCodeMatch[1],
    /setAttribute\(\s*['"]aria-expanded['"]\s*,/,
    'toggleCode() must update aria-expanded'
);

// 3. Assert #script-status has role="status" and aria-live="polite"
const scriptStatusMatch = /<span\b[^>]*\bid="script-status"[^>]*>/i.exec(html);
assert.ok(scriptStatusMatch, 'Expected #script-status element');
const scriptStatusTag = scriptStatusMatch[0];
assert.match(scriptStatusTag, /\brole="status"/i, '#script-status must have role="status"');
assert.match(scriptStatusTag, /\baria-live="polite"/i, '#script-status must have aria-live="polite"');

// 4. Assert #script-display has tabindex="0" and userscript accessibility features
const scriptDisplayMatch = /<pre\b([^>]*\bid="script-display"[^>]*)>([\s\S]*?)<\/pre>/i.exec(html);
assert.ok(scriptDisplayMatch, 'Expected <pre id="script-display"> element');
const scriptDisplayAttrs = scriptDisplayMatch[1];
assert.match(scriptDisplayAttrs, /\btabindex="0"/i, '#script-display must have tabindex="0"');

const userscript = decodeHtmlEntities(scriptDisplayMatch[2]);
assert.match(
    userscript,
    /(?:role="dialog"|setAttribute\(\s*['"]role['"]\s*,\s*['"]dialog['"]\s*\))/,
    'Userscript panel must define role="dialog"'
);
assert.ok(
    userscript.includes('<button type="button" id="ball"'),
    'Userscript must define <button type="button" id="ball"'
);
assert.ok(
    userscript.includes('<button type="button" id="p-close"'),
    'Userscript must define <button type="button" id="p-close"'
);
assert.ok(
    userscript.includes('<label for='),
    'Userscript must associate inputs with <label for='
);
assert.match(
    userscript,
    /e\.key\s*===\s*['"]Escape['"]/,
    "Userscript must handle e.key === 'Escape'"
);

// 4b. Assert drag-alternative .pos-btn corner buttons, role="group", and moveBallToCorner aria-pressed updates
assert.match(
    userscript,
    /<div\b[^>]*\bclass="pos-row"[^>]*\brole="group"[^>]*\baria-label="[^"]+"[^>]*>/,
    'Userscript corner position controls must use a role="group" container with aria-label'
);
for (const corner of ['tl', 'tr', 'bl', 'br']) {
    const cornerBtnRe = new RegExp(
        `<button\\b[^>]*\\btype="button"[^>]*\\bclass="pos-btn"[^>]*\\bdata-corner="${corner}"[^>]*\\baria-label="[^"]+"[^>]*>`
    );
    assert.match(
        userscript,
        cornerBtnRe,
        `Userscript must define accessible .pos-btn button for corner "${corner}"`
    );
}
const moveBallToCornerStart = /const\s+moveBallToCorner\s*=\s*\(\s*corner\s*\)\s*=>\s*\{/.exec(userscript);
assert.ok(moveBallToCornerStart, 'Userscript must define moveBallToCorner(corner)');
const bodyStartIdx = moveBallToCornerStart.index + moveBallToCornerStart[0].length;
let braceDepth = 1;
let bodyEndIdx = bodyStartIdx;
while (bodyEndIdx < userscript.length && braceDepth > 0) {
    const ch = userscript[bodyEndIdx];
    if (ch === '{') braceDepth++;
    else if (ch === '}') braceDepth--;
    bodyEndIdx++;
}
assert.equal(braceDepth, 0, 'Expected balanced braces in moveBallToCorner(corner)');
const moveBallToCornerBody = userscript.slice(bodyStartIdx, bodyEndIdx - 1);
for (const corner of ['tl', 'tr', 'bl', 'br']) {
    assert.match(
        moveBallToCornerBody,
        new RegExp(`\\b${corner}\\s*:`),
        `moveBallToCorner() must define coordinates for corner "${corner}"`
    );
}
assert.match(
    moveBallToCornerBody,
    /setAttribute\(\s*['"]aria-pressed['"]\s*,\s*String\(\s*btn\.dataset\.corner\s*===\s*corner\s*\)\s*\)/,
    'moveBallToCorner() must update aria-pressed on .pos-btn buttons'
);
assert.match(
    userscript,
    /posBtns\.forEach\(\s*btn\s*=>\s*\{\s*btn\.addEventListener\(\s*['"]click['"]\s*,\s*\(\s*\)\s*=>\s*moveBallToCorner\(\s*btn\.dataset\.corner\s*\)\s*\)/,
    '.pos-btn click handlers must invoke moveBallToCorner(btn.dataset.corner)'
);

// 5. Compute WCAG 2.2 relative luminance contrast ratios (>= 4.5:1)
const pageStyleMatch = /<style\b[^>]*>([\s\S]*?)<\/style>/i.exec(html);
assert.ok(pageStyleMatch, 'Expected <style> block in index.html');
const pageCss = pageStyleMatch[1];

const userscriptStyleMatch = /style\.textContent\s*=\s*'([^']+)'/.exec(userscript);
assert.ok(userscriptStyleMatch, 'Expected userscript style.textContent CSS');
const userscriptCss = userscriptStyleMatch[1];

const lightRootMatch = /:root\s*\{([^}]*)\}/.exec(pageCss);
const pageLightTokens = lightRootMatch ? parseCssTokens(lightRootMatch[1]) : {};
const darkRootMatch = /@media\s*\(prefers-color-scheme:\s*dark\)\s*\{\s*:root\s*\{([^}]*)\}/.exec(pageCss);
const pageDarkTokens = darkRootMatch
    ? { ...pageLightTokens, ...parseCssTokens(darkRootMatch[1]) }
    : null;

const hostMatch = /:host\s*\{([^}]*)\}/.exec(userscriptCss);
const userscriptTokens = hostMatch ? parseCssTokens(hostMatch[1]) : {};

const contrastTargets = [
    { name: '.btn-copy (light)', css: pageCss, selector: '.btn-copy', tokens: pageLightTokens },
    ...(pageDarkTokens
        ? [{ name: '.btn-copy (dark)', css: pageCss, selector: '.btn-copy', tokens: pageDarkTokens }]
        : []),
    { name: '#ball', css: userscriptCss, selector: '#ball', tokens: userscriptTokens },
    { name: '#ball-close', css: userscriptCss, selector: '#ball-close', tokens: userscriptTokens },
];

for (const target of contrastTargets) {
    const ruleBody = extractCssRule(target.css, target.selector);
    const bgColor = parseCssColor(extractCssProperty(ruleBody, 'background'), target.tokens);
    const fgColor = parseCssColor(extractCssProperty(ruleBody, 'color'), target.tokens);
    const ratio = contrastRatio(fgColor, bgColor);
    assert.ok(
        ratio >= 4.5,
        `Expected WCAG AA contrast >= 4.5:1 for ${target.name}, got ${ratio.toFixed(2)}:1`
    );
}

// 6. Assert WCAG 2.2 SC 1.4.10 Reflow rules on configuration page and embedded userscript panel
const codeHeaderRule = extractCssRule(pageCss, '.code-header');
assert.equal(
    extractCssProperty(codeHeaderRule, 'flex-wrap'),
    'wrap',
    '.code-header must set flex-wrap: wrap'
);
assert.ok(
    extractCssProperty(codeHeaderRule, 'gap'),
    '.code-header must set a gap for wrapped items'
);

const tokenInputRule = extractCssRule(pageCss, '.token-input');
assert.equal(
    extractCssProperty(tokenInputRule, 'box-sizing'),
    'border-box',
    '.token-input must set box-sizing: border-box'
);
assert.equal(
    extractCssProperty(tokenInputRule, 'min-width'),
    '0',
    '.token-input must set min-width: 0 to allow shrinking at 320px'
);
assert.equal(
    extractCssProperty(tokenInputRule, 'width'),
    '100%',
    '.token-input must set width: 100%'
);
assert.match(
    pageCss,
    /@media\s*\(max-width:\s*480px\)\s*\{[\s\S]*overflow-wrap:\s*anywhere/,
    'Expected @media (max-width: 480px) block with overflow-wrap: anywhere for narrow viewports'
);

const panelRule = extractCssRule(userscriptCss, '#panel');
assert.equal(
    extractCssProperty(panelRule, 'box-sizing'),
    'border-box',
    'Userscript #panel must set box-sizing: border-box'
);
assert.match(
    extractCssProperty(panelRule, 'width'),
    /min\(\s*340px\s*,\s*calc\(\s*100vw\s*-\s*24px\s*\)\s*\)/,
    'Userscript #panel width must be capped with min(340px, calc(100vw - 24px))'
);
assert.match(
    extractCssProperty(panelRule, 'max-height'),
    /calc\(\s*100vh\s*-\s*24px\s*\)/,
    'Userscript #panel must bound max-height to calc(100vh - 24px)'
);
assert.equal(
    extractCssProperty(panelRule, 'overflow-y'),
    'auto',
    'Userscript #panel must set overflow-y: auto'
);

const btnsRule = extractCssRule(userscriptCss, '.btns');
assert.equal(
    extractCssProperty(btnsRule, 'flex-wrap'),
    'wrap',
    'Userscript .btns must set flex-wrap: wrap'
);
assert.match(
    userscriptCss,
    /@media\s*\(max-width:\s*360px\)\s*\{\s*\.pos-btns\s*\{\s*grid-template-columns:\s*repeat\(\s*2\s*,\s*1fr\s*\)\s*;\s*\}\s*\}/,
    'Userscript Shadow DOM must switch .pos-btns to 2 columns at max-width: 360px'
);

console.log('All index.html accessibility tests passed.');
