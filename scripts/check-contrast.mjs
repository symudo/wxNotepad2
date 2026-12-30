#!/usr/bin/env node
/**
 * Zero-dependency WCAG 2.2 contrast verification script for wxNotepad2/index.html.
 * Verifies:
 *   - SC 1.4.3 Contrast (Minimum): >= 4.5:1 for normal text pairs
 *   - SC 1.4.11 Non-text Contrast: >= 3.0:1 for UI control borders and focus indicators
 */

import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const indexPath = path.resolve(__dirname, '..', 'index.html');
const html = fs.readFileSync(indexPath, 'utf8');

function parseHex(hex) {
    const clean = hex.trim().replace(/^#/, '');
    if (!/^[0-9a-fA-F]{3}$|^[0-9a-fA-F]{6}$/.test(clean)) {
        throw new Error(`Invalid hex color: ${hex}`);
    }
    const full = clean.length === 3
        ? clean.split('').map(c => c + c).join('')
        : clean;
    return [
        parseInt(full.slice(0, 2), 16),
        parseInt(full.slice(2, 4), 16),
        parseInt(full.slice(4, 6), 16),
    ];
}

function relativeLuminance(hex) {
    const [r, g, b] = parseHex(hex).map(v => {
        const s = v / 255;
        return s <= 0.04045 ? s / 12.92 : Math.pow((s + 0.055) / 1.055, 2.4);
    });
    return 0.2126 * r + 0.7152 * g + 0.0722 * b;
}

function contrastRatio(fg, bg) {
    const l1 = relativeLuminance(fg);
    const l2 = relativeLuminance(bg);
    const lighter = Math.max(l1, l2);
    const darker = Math.min(l1, l2);
    return (lighter + 0.05) / (darker + 0.05);
}

function parseTokens(cssBlock) {
    const tokens = {};
    const re = /(--[a-zA-Z0-9-]+)\s*:\s*(#[0-9a-fA-F]{3,6})\s*;/g;
    let m;
    while ((m = re.exec(cssBlock)) !== null) {
        tokens[m[1]] = m[2].toLowerCase();
    }
    return tokens;
}

// Extract page <style> block
const styleMatch = html.match(/<style>([\s\S]*?)<\/style>/);
if (!styleMatch) {
    console.error('ERROR: Could not find <style> block in index.html');
    process.exit(1);
}
const pageStyle = styleMatch[1];

// Extract light :root block (first :root before @media)
const lightRootMatch = pageStyle.match(/:root\s*\{([^}]*)\}/);
if (!lightRootMatch) {
    console.error('ERROR: Could not find light :root token block');
    process.exit(1);
}
const lightTokens = parseTokens(lightRootMatch[1]);

// Extract dark @media (prefers-color-scheme: dark) :root block
const darkMediaMatch = pageStyle.match(/@media\s*\(prefers-color-scheme:\s*dark\)\s*\{\s*:root\s*\{([^}]*)\}/);
if (!darkMediaMatch) {
    console.error('ERROR: Could not find dark theme :root token block');
    process.exit(1);
}
const darkTokens = { ...lightTokens, ...parseTokens(darkMediaMatch[1]) };

// Extract embedded userscript :host block
const hostMatch = html.match(/:host\s*\{([^}]*)\}/);
if (!hostMatch) {
    console.error('ERROR: Could not find userscript :host token block');
    process.exit(1);
}
const userscriptTokens = parseTokens(hostMatch[1]);

const pageChecks = [
    // Normal text (>= 4.5:1)
    { label: 'body text on page', fg: '--text-primary', bg: '--bg-page', min: 4.5 },
    { label: 'card text on card', fg: '--text-primary', bg: '--bg-card', min: 4.5 },
    { label: 'code header text on code header', fg: '--text-primary', bg: '--bg-code-header', min: 4.5 },
    { label: 'code block text on code block', fg: '--text-code-block', bg: '--bg-code-block', min: 4.5 },
    { label: 'h1 accent-fg on page', fg: '--accent-fg', bg: '--bg-page', min: 4.5 },
    { label: 'accent-on-fill on accent-fill', fg: '--accent-on-fill', bg: '--accent-fill', min: 4.5 },
    { label: 'copy button text on copy fill', fg: '--btn-on-fill', bg: '--btn-copy-fill', min: 4.5 },
    { label: 'toggle button text on toggle fill', fg: '--btn-on-fill', bg: '--btn-toggle-fill', min: 4.5 },
    { label: 'status ok text on code header', fg: '--status-ok-fg', bg: '--bg-code-header', min: 4.5 },
    { label: 'notice strong on notice bg', fg: '--notice-strong-fg', bg: '--notice-bg', min: 4.5 },
    { label: 'notice body text on notice bg', fg: '--text-primary', bg: '--notice-bg', min: 4.5 },
    { label: 'token hint muted on notice bg', fg: '--text-muted', bg: '--notice-bg', min: 4.5 },
    { label: 'token hint error on notice bg', fg: '--status-error-fg', bg: '--notice-bg', min: 4.5 },
    { label: 'token hint ok on notice bg', fg: '--status-ok-fg', bg: '--notice-bg', min: 4.5 },
    { label: 'link card hover text on hover bg', fg: '--text-primary', bg: '--link-hover-bg', min: 4.5 },
    // Non-text UI borders & focus (>= 3.0:1)
    { label: 'notice border on notice bg', fg: '--notice-border', bg: '--notice-bg', min: 3.0 },
    { label: 'notice border on page bg', fg: '--notice-border', bg: '--bg-page', min: 3.0 },
    { label: 'token input border on notice bg', fg: '--border-control', bg: '--notice-bg', min: 3.0 },
    { label: 'token input border on card bg', fg: '--border-control', bg: '--bg-card', min: 3.0 },
    { label: 'link card border on card bg', fg: '--border-control', bg: '--bg-card', min: 3.0 },
    { label: 'link card hover border on hover bg', fg: '--link-hover-border', bg: '--link-hover-bg', min: 3.0 },
    { label: 'focus ring on card bg', fg: '--focus-ring', bg: '--bg-card', min: 3.0 },
    { label: 'focus ring on notice bg', fg: '--focus-ring', bg: '--notice-bg', min: 3.0 },
];

const userscriptChecks = [
    // Normal text (>= 4.5:1)
    { label: 'ball text on accent fill', fg: '--wx-accent-on-fill', bg: '--wx-accent-fill', min: 4.5 },
    { label: 'ball close text on danger fill', fg: '--wx-accent-on-fill', bg: '--wx-danger-fill', min: 4.5 },
    { label: 'panel text on surface', fg: '--wx-text', bg: '--wx-surface', min: 4.5 },
    { label: 'panel muted text on surface', fg: '--wx-text-muted', bg: '--wx-surface', min: 4.5 },
    { label: 'action button text on muted surface', fg: '--wx-text', bg: '--wx-surface-muted', min: 4.5 },
    { label: 'action button hover text on hover surface', fg: '--wx-text', bg: '--wx-surface-hover', min: 4.5 },
    { label: 'get button text on get bg', fg: '--wx-text', bg: '--wx-btn-get-bg', min: 4.5 },
    { label: 'active corner button text on accent fill', fg: '--wx-accent-on-fill', bg: '--wx-accent-fill', min: 4.5 },
    // Non-text UI borders & focus (>= 3.0:1)
    { label: 'input/button border on surface', fg: '--wx-border', bg: '--wx-surface', min: 3.0 },
    { label: 'button border on muted surface', fg: '--wx-border', bg: '--wx-surface-muted', min: 3.0 },
    { label: 'get button border on surface', fg: '--wx-btn-get-border', bg: '--wx-surface', min: 3.0 },
    { label: 'get button border on get bg', fg: '--wx-btn-get-border', bg: '--wx-btn-get-bg', min: 3.0 },
    { label: 'focus ring on surface', fg: '--wx-accent-fg', bg: '--wx-surface', min: 3.0 },
];

let failures = 0;

function runSuite(suiteName, tokens, checks) {
    console.log(`\n[${suiteName}]`);
    for (const check of checks) {
        const fgHex = tokens[check.fg];
        const bgHex = tokens[check.bg];
        if (!fgHex || !bgHex) {
            console.error(`  FAIL  ${check.label}: missing token (${check.fg}=${fgHex}, ${check.bg}=${bgHex})`);
            failures++;
            continue;
        }
        const ratio = contrastRatio(fgHex, bgHex);
        const pass = ratio >= check.min;
        const status = pass ? 'PASS' : 'FAIL';
        console.log(`  ${status}  ${ratio.toFixed(2)}:1 (min ${check.min.toFixed(1)}:1)  ${check.label} (${fgHex} on ${bgHex})`);
        if (!pass) failures++;
    }
}

runSuite('index.html — Light Theme', lightTokens, pageChecks);
runSuite('index.html — Dark Theme', darkTokens, pageChecks);
runSuite('index.html — Embedded Userscript Shadow DOM', userscriptTokens, userscriptChecks);

if (failures > 0) {
    console.error(`\nContrast check failed with ${failures} violation(s).`);
    process.exit(1);
}
console.log('\nAll contrast checks passed!');
