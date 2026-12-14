// Netloom licence server - Copyright (C) 2026 Fatih Yenigün. GPL-3.0-or-later.
//
// The frame every web page shares: header with the menu and the language switch, footer with the
// legal links, light and dark colours, and the security headers. Scripts and styles run only with
// the page's nonce; pages load nothing from other sites.

import { base64UrlEncode, randomBytes } from "./crypto.ts";

export type Lang = "tr" | "en";

/** A page in both languages: its path in Turkish and in English (no leading slash). */
export interface PagePair {
    tr: string;
    en: string;
}

export const LINKS = {
    home: { tr: "tr", en: "en" },
    pricing: { tr: "fiyat", en: "pricing" },
    student: { tr: "ogrenci", en: "student" },
    account: { tr: "hesap", en: "account" },
    terms: { tr: "kosullar", en: "terms" },
    refunds: { tr: "iade", en: "refunds" },
    privacy: { tr: "gizlilik", en: "privacy" },
    contact: { tr: "iletisim", en: "contact" },
    key: { tr: "anahtar", en: "key" },
} satisfies Record<string, PagePair>;

export type LinkName = keyof typeof LINKS;

const LABELS = {
    tr: {
        pricing: "Fiyat", student: "Öğrenciler", account: "Hesap", terms: "Satış koşulları", refunds: "İade",
        privacy: "Gizlilik", contact: "İletişim", key: "Master anahtar", switchTo: "English",
        menu: "Ana menü",
    },
    en: {
        pricing: "Pricing", student: "Students", account: "Account", terms: "Terms of sale", refunds: "Refunds",
        privacy: "Privacy", contact: "Contact", key: "Master key", switchTo: "Türkçe", menu: "Main menu",
    },
};

export const OPERATOR = "Fatih Yenigün";

export function escapeHtml(text: string): string {
    return text.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;").replace(/"/g, "&quot;");
}

/** JSON that is safe inside a <script> element. */
export function scriptJson(value: unknown): string {
    return JSON.stringify(value).replace(/</g, "\\u003c");
}

/** "/fiyat" for Turkish, "/pricing" for English. */
export function href(name: LinkName, lang: Lang): string {
    return "/" + LINKS[name][lang];
}

export interface PageSpec {
    lang: Lang;
    /** <title>; the page writes its own <h1> */
    title: string;
    description?: string;
    /** the menu item to mark as the current page */
    current?: LinkName;
    /** the same page in the other language */
    alternate: PagePair;
    width?: "narrow" | "prose" | "wide";
    /** trusted HTML, already escaped */
    body: string;
    script?: string;
    /** JSON handed to the script in <script id="netloom-config"> */
    config?: unknown;
    /** false keeps the page out of search engines (pages with forms) */
    index?: boolean;
    status?: number;
    extraHeaders?: Record<string, string>;
}

const STYLE = `
:root { --bg: #f6f7f9; --card: #fff; --text: #14171c; --muted: #5b6471; --line: #d6dae0; --accent: #1f4e8c;
        --on-accent: #fff; --soft: #eaf0f8; --ok: #1d6b3a; --bad: #a3271f; color-scheme: light dark; }
@media (prefers-color-scheme: dark) {
    :root { --bg: #101317; --card: #181c22; --text: #e8ebef; --muted: #9aa3ae; --line: #2c323a; --accent: #7fb0f0;
            --on-accent: #0b1220; --soft: #1a2431; --ok: #6fcf8f; --bad: #f08a80; }
}
* { box-sizing: border-box; }
html { -webkit-text-size-adjust: 100%; }
body { margin: 0; background: var(--bg); color: var(--text); font: 16px/1.55 -apple-system, "Segoe UI", Roboto,
       sans-serif; display: flex; flex-direction: column; min-height: 100vh; }
a { color: var(--accent); }
header.site { background: var(--card); border-bottom: 1px solid var(--line); }
.bar { max-width: 64rem; margin: 0 auto; padding: .7rem 1rem; display: flex; align-items: center; gap: .5rem 1.25rem;
       flex-wrap: wrap; }
.brand { display: flex; align-items: center; gap: .55rem; font-weight: 700; font-size: 1.15rem; color: var(--text);
         text-decoration: none; margin-right: auto; }
.brand img { width: 30px; height: 30px; border-radius: 7px; }
nav.site { display: flex; gap: .25rem 1.1rem; flex-wrap: wrap; }
nav.site a { color: var(--text); text-decoration: none; font-weight: 500; }
nav.site a[aria-current="page"] { color: var(--accent); }
nav.site a.lang { color: var(--muted); }
main { width: 100%; max-width: 64rem; margin: 0 auto; padding: 2.25rem 1rem 3rem; flex: 1; }
main.narrow { max-width: 32rem; }
main.prose { max-width: 46rem; }
footer.site { border-top: 1px solid var(--line); color: var(--muted); font-size: .9rem; }
footer.site .bar { padding-top: 1.1rem; padding-bottom: 1.6rem; }
footer.site a { color: var(--muted); }
footer.site .copy { margin-left: auto; }
h1 { font-size: 1.6rem; line-height: 1.25; margin: 0 0 .9rem; }
h2 { font-size: 1.2rem; margin: 2rem 0 .6rem; }
h3 { font-size: 1.02rem; margin: 1.2rem 0 .4rem; }
p, ul, ol { margin: 0 0 1rem; }
li { margin-bottom: .35rem; }
.muted { color: var(--muted); font-size: .92rem; }
.card { background: var(--card); border: 1px solid var(--line); border-radius: 12px; padding: 1.5rem; }
.card + .card { margin-top: 1rem; }
.or { text-align: center; margin: 1rem 0 0; }
label { display: block; font-weight: 600; margin: 1rem 0 .35rem; }
input { width: 100%; font: inherit; padding: .6rem .7rem; border: 1px solid var(--line); border-radius: 8px;
        background: var(--bg); color: var(--text); }
input.mono { font-family: ui-monospace, Menlo, monospace; }
input.code { letter-spacing: .4em; font-size: 1.25rem; }
button, .button { display: inline-block; margin-top: 1rem; font: inherit; font-weight: 600; padding: .6rem 1.1rem;
                  border: 0; border-radius: 8px; background: var(--accent); color: var(--on-accent); cursor: pointer;
                  text-decoration: none; }
button.alt, .button.alt { background: var(--bg); color: var(--text); border: 1px solid var(--line); }
button.wide { display: block; width: 100%; }
button.link { background: none; color: var(--accent); padding: 0; margin-left: 1rem; font-weight: 500; }
button.danger { background: var(--bad); color: var(--on-accent); }
button[disabled] { opacity: .55; cursor: default; }
.message { min-height: 1.5rem; margin: 1rem 0 0; }
.ok { color: var(--ok); }
.bad { color: var(--bad); }
[hidden] { display: none !important; }
h1 + .lead, .lead { font-size: 1.12rem; }
h2.first { margin-top: 0; }
.small { font-size: .85rem; }
.note { background: var(--soft); border-radius: 10px; padding: .9rem 1.1rem; }
.hero { display: grid; grid-template-columns: 1.05fr 1fr; gap: 2rem; align-items: center; margin-bottom: 1.5rem; }
.hero h1 { font-size: 2.1rem; }
.hero .button { margin-right: .5rem; }
figure { margin: 0; }
figure img { width: 100%; height: auto; display: block; border-radius: 10px; border: 1px solid var(--line); }
figcaption { color: var(--muted); font-size: .88rem; margin-top: .45rem; }
.grid { display: grid; grid-template-columns: repeat(auto-fit, minmax(16rem, 1fr)); gap: 1rem; margin-bottom: 1rem; }
.grid .card { padding: 1.15rem 1.25rem; }
.grid .card + .card { margin-top: 0; }
.card h3 { margin-top: 0; }
.card ul { padding-left: 1.15rem; margin-bottom: 0; }
.card > p:last-child { margin-bottom: 0; }
.shots { display: grid; grid-template-columns: repeat(3, 1fr); gap: 1rem; margin-bottom: 1rem; }
.plans { display: grid; grid-template-columns: repeat(auto-fit, minmax(16rem, 1fr)); gap: 1rem; margin: 1.5rem 0; }
.plans .card + .card { margin-top: 0; }
.plan { display: flex; flex-direction: column; align-items: flex-start; }
.plan h2 { margin: 0; }
.plan ul { flex: 1; margin-bottom: .5rem; }
.plan.featured { border: 2px solid var(--accent); }
.price { font-size: 1.9rem; font-weight: 700; margin: .3rem 0 .6rem; }
.price small { font-size: .95rem; font-weight: 500; color: var(--muted); }
.faq h3 { margin-top: 1.4rem; }
dl.facts { display: grid; grid-template-columns: max-content 1fr; gap: .35rem 1rem; margin: 0 0 1rem; }
dl.facts dt { color: var(--muted); }
dl.facts dd { margin: 0; font-weight: 600; overflow-wrap: anywhere; }
ul.devices { list-style: none; padding: 0; margin: 0; }
ul.devices li { display: flex; justify-content: space-between; align-items: center; gap: 1rem; padding: .7rem 0;
                border-top: 1px solid var(--line); margin: 0; }
ul.devices li button { margin-top: 0; flex: none; }
main.prose h2 { font-size: 1.15rem; }
@media (max-width: 760px) {
    .hero { grid-template-columns: 1fr; }
    .hero h1 { font-size: 1.7rem; }
    .shots { grid-template-columns: 1fr; }
    footer.site .copy { margin-left: 0; }
}
`;

/** The whole page as a response, with its own nonce. */
export function htmlPage(spec: PageSpec): Response {
    const { lang } = spec;
    const e = escapeHtml;
    const l = LABELS[lang];
    const nonce = base64UrlEncode(randomBytes(16));
    const other: Lang = lang === "tr" ? "en" : "tr";
    const item = (name: LinkName) => `<a href="${href(name, lang)}"`
        + (spec.current === name ? ` aria-current="page"` : "") + `>${e(l[name as keyof typeof l])}</a>`;
    const footerLink = (name: LinkName) => `<a href="${href(name, lang)}">${e(l[name as keyof typeof l])}</a>`;

    const html = `<!doctype html>
<html lang="${lang}">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
${spec.index === false ? `<meta name="robots" content="noindex">\n` : ""}<title>${e(spec.title)}</title>
${spec.description ? `<meta name="description" content="${e(spec.description)}">\n` : ""}<link rel="icon" href="/img/netloom-64.png">
<link rel="alternate" hreflang="${other}" href="/${spec.alternate[other]}">
<style nonce="${nonce}">${STYLE}</style>
</head>
<body>
<header class="site"><div class="bar">
<a class="brand" href="${href("home", lang)}"><img src="/img/netloom-64.png" alt="" width="30" height="30">Netloom</a>
<nav class="site" aria-label="${e(l.menu)}">${item("pricing")}${item("student")}${item("account")}<a class="lang" href="/${spec.alternate[other]}" lang="${other}">${e(l.switchTo)}</a></nav>
</div></header>
<main class="${spec.width ?? "wide"}">
${spec.body}
</main>
<footer class="site"><div class="bar">
${footerLink("terms")}${footerLink("refunds")}${footerLink("privacy")}${footerLink("contact")}${footerLink("key")}
<span class="copy">© 2026 ${OPERATOR}</span>
</div></footer>
${spec.config === undefined ? "" : `<script type="application/json" id="netloom-config">${scriptJson(spec.config)}</script>\n`}${spec.script ? `<script nonce="${nonce}">${spec.script}</script>\n` : ""}</body>
</html>
`;

    return new Response(html, {
        status: spec.status ?? 200,
        headers: {
            "content-type": "text/html; charset=utf-8",
            "cache-control": "no-store",
            "content-security-policy": `default-src 'none'; script-src 'nonce-${nonce}'; style-src 'nonce-${nonce}'; `
                + "connect-src 'self'; img-src 'self'; form-action 'none'; frame-ancestors 'none'; base-uri 'none'",
            "x-content-type-options": "nosniff",
            "referrer-policy": "no-referrer",
            "x-frame-options": "DENY",
            ...spec.extraHeaders,
        },
    });
}
