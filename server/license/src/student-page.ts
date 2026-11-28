// Netloom licence server - Copyright (C) 2026 Seyhan Labs. GPL-3.0-or-later.
//
// The student licence web page (/ogrenci in Turkish, /student in English). The student licence is
// granted only here, never inside the app (App Review guideline 3.1.1); afterwards the student
// signs in to the app with the same address and the licence shows up.

import { base64UrlEncode, randomBytes } from "./crypto.ts";

const TEXT = {
    tr: {
        title: "Netloom öğrenci lisansı",
        intro: "Okulunun e-posta adresiyle Netloom Pro'yu bir yıl ücretsiz kullan. Öğrenciliğin sürdükçe "
            + "her yıl buradan yenileyebilirsin.",
        hint: "Okul adresi örnekleri: ad@ogr.universite.edu.tr, ad@universite.edu, ad@kolej.ac.uk",
        email: "Okul e-posta adresin",
        send: "Kod gönder",
        code: "E-postadaki 6 haneli kod",
        verify: "Doğrula",
        other: "Başka bir adres",
        privacy: "Adresin yalnız lisansın için saklanır. Hesabını Netloom uygulamasında Pro ekranından "
            + "silebilirsin.",
        switchLabel: "English",
        switchHref: "/student",
        msg: {
            sent: "Kodu {email} adresine gönderdik. Gelmediyse istenmeyen klasörüne bak.",
            granted: "Öğrenci lisansın {date} tarihine kadar etkin. Netloom'da Pro ekranından aynı adresle "
                + "giriş yap; lisans orada görünür.",
            active: "Öğrenci lisansın zaten {date} tarihine kadar etkin. Bitişine 30 gün kala buradan "
                + "yenileyebilirsin.",
            invalid_email: "Bu bir e-posta adresi gibi görünmüyor.",
            not_academic: "Bu adres okul adresi olarak tanınmadı (.edu, .edu.tr, .ac.uk gibi). Okulun "
                + "başka bir alan adı kullanıyorsa bize bildir.",
            cooldown: "Yeni kod için {n} saniye bekle.",
            rate_limited: "Çok fazla istek geldi. Biraz sonra yeniden dene.",
            invalid_code: "Kod yanlış. Kalan deneme: {n}.",
            code_expired: "Kodun süresi doldu; yeni kod iste.",
            too_many_attempts: "Çok fazla yanlış deneme; yeni kod iste.",
            student_limit: "Bu adres öğrenci lisansını en çok verilebilen yıl kadar aldı.",
            mail_failed: "E-posta gönderilemedi. Biraz sonra yeniden dene.",
            mail_unavailable: "E-posta gönderimi şu an kapalı. Daha sonra yeniden dene.",
            error: "Bir şeyler ters gitti. Biraz sonra yeniden dene.",
        },
    },
    en: {
        title: "Netloom student licence",
        intro: "Use Netloom Pro free for a year with your school email address. Renew it here every year "
            + "while you are a student.",
        hint: "School addresses look like name@school.edu, name@uni.edu.tr or name@college.ac.uk",
        email: "Your school email address",
        send: "Send code",
        code: "6-digit code from the email",
        verify: "Verify",
        other: "Use another address",
        privacy: "Your address is kept only for your licence. You can delete your account in Netloom, "
            + "on the Pro screen.",
        switchLabel: "Türkçe",
        switchHref: "/ogrenci",
        msg: {
            sent: "We sent the code to {email}. If it does not arrive, look in your spam folder.",
            granted: "Your student licence is active until {date}. In Netloom, sign in on the Pro screen with "
                + "the same address and the licence shows up there.",
            active: "Your student licence is already active until {date}. You can renew it here in its last "
                + "30 days.",
            invalid_email: "That does not look like an email address.",
            not_academic: "This address is not recognised as a school address (.edu, .edu.tr, .ac.uk ...). "
                + "If your school uses another domain, let us know.",
            cooldown: "Wait {n} seconds for a new code.",
            rate_limited: "Too many requests. Try again a little later.",
            invalid_code: "Wrong code. Tries left: {n}.",
            code_expired: "The code has expired; ask for a new one.",
            too_many_attempts: "Too many wrong tries; ask for a new code.",
            student_limit: "This address has had the student licence for the most years allowed.",
            mail_failed: "The email could not be sent. Try again a little later.",
            mail_unavailable: "Sending email is switched off right now. Try again later.",
            error: "Something went wrong. Try again a little later.",
        },
    },
};

function escapeHtml(text: string): string {
    return text.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;").replace(/"/g, "&quot;");
}

/** JSON that is safe inside a <script> element. */
function scriptJson(value: unknown): string {
    return JSON.stringify(value).replace(/</g, "\\u003c");
}

export function studentPage(lang: "tr" | "en"): Response {
    const t = TEXT[lang];
    const nonce = base64UrlEncode(randomBytes(16));
    const e = escapeHtml;

    const html = `<!doctype html>
<html lang="${lang}">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<meta name="robots" content="noindex">
<title>${e(t.title)}</title>
<style nonce="${nonce}">
:root { --bg: #f6f7f9; --card: #fff; --text: #14171c; --muted: #5b6471; --line: #d6dae0; --accent: #1f4e8c;
        --ok: #1d6b3a; --bad: #a3271f; color-scheme: light dark; }
@media (prefers-color-scheme: dark) {
    :root { --bg: #101317; --card: #181c22; --text: #e8ebef; --muted: #9aa3ae; --line: #2c323a; --accent: #7fb0f0;
            --ok: #6fcf8f; --bad: #f08a80; }
}
* { box-sizing: border-box; }
body { margin: 0; background: var(--bg); color: var(--text); font: 16px/1.5 -apple-system, "Segoe UI", Roboto,
       sans-serif; }
main { max-width: 30rem; margin: 0 auto; padding: 2.5rem 1rem; }
.card { background: var(--card); border: 1px solid var(--line); border-radius: 12px; padding: 1.5rem; }
h1 { font-size: 1.4rem; margin: 0 0 .75rem; }
p { margin: 0 0 1rem; }
.muted { color: var(--muted); font-size: .9rem; }
label { display: block; font-weight: 600; margin: 1rem 0 .35rem; }
input { width: 100%; font: inherit; padding: .6rem .7rem; border: 1px solid var(--line); border-radius: 8px;
        background: var(--bg); color: var(--text); }
input#code { letter-spacing: .4em; font-family: ui-monospace, Menlo, monospace; font-size: 1.25rem; }
button { margin-top: 1rem; font: inherit; font-weight: 600; padding: .6rem 1.1rem; border: 0; border-radius: 8px;
         background: var(--accent); color: #fff; cursor: pointer; }
@media (prefers-color-scheme: dark) { button { color: #0b1220; } }
button.link { background: none; color: var(--accent); padding: 0; margin-left: 1rem; font-weight: 500; }
button[disabled] { opacity: .55; cursor: default; }
#message { min-height: 1.5rem; margin-top: 1rem; }
#message.ok { color: var(--ok); }
#message.bad { color: var(--bad); }
[hidden] { display: none !important; }
footer { margin-top: 1rem; display: flex; justify-content: space-between; gap: 1rem; }
a { color: var(--accent); }
</style>
</head>
<body>
<main>
<div class="card">
<h1>${e(t.title)}</h1>
<p>${e(t.intro)}</p>
<p class="muted">${e(t.hint)}</p>
<form id="start" novalidate>
<label for="email">${e(t.email)}</label>
<input id="email" type="email" autocomplete="email" inputmode="email" maxlength="254" required>
<button type="submit">${e(t.send)}</button>
</form>
<form id="verify" hidden novalidate>
<label for="code">${e(t.code)}</label>
<input id="code" inputmode="numeric" autocomplete="one-time-code" maxlength="6" pattern="[0-9]{6}" required>
<button type="submit">${e(t.verify)}</button><button type="button" class="link" id="again">${e(t.other)}</button>
</form>
<p id="message" role="status" aria-live="polite"></p>
</div>
<footer><span class="muted">${e(t.privacy)}</span><a href="${t.switchHref}">${e(t.switchLabel)}</a></footer>
</main>
<script nonce="${nonce}">
(() => {
    const lang = ${scriptJson(lang)};
    const msg = ${scriptJson(t.msg)};
    const $ = (id) => document.getElementById(id);
    const startForm = $("start"), verifyForm = $("verify"), message = $("message");
    let email = "";

    const fill = (text, values) => text.replace(/\\{(\\w+)\\}/g, (_, k) => String(values[k] ?? ""));
    const date = (seconds) => new Date(seconds * 1000).toLocaleDateString(lang, { year: "numeric", month: "long",
                                                                                  day: "numeric" });
    const show = (text, ok) => { message.textContent = text; message.className = ok ? "ok" : "bad"; };

    async function post(path, body) {
        const response = await fetch(path, { method: "POST", headers: { "content-type": "application/json" },
                                             body: JSON.stringify(body) });
        let data = {};
        try { data = await response.json(); } catch {}
        return { ok: response.ok, data };
    }

    function showError(data) {
        const text = msg[data.error] ?? msg.error;
        show(fill(text, { n: data.retry_after ?? data.attempts_left ?? "" }), false);
    }

    async function busy(form, work) {
        const buttons = form.querySelectorAll("button");
        buttons.forEach((b) => { b.disabled = true; });
        try { await work(); } catch { show(msg.error, false); } finally { buttons.forEach((b) => { b.disabled = false; }); }
    }

    startForm.addEventListener("submit", (event) => {
        event.preventDefault();
        busy(startForm, async () => {
            email = $("email").value.trim();
            const { ok, data } = await post("/v1/student/start", { email, lang });
            if (!ok) { showError(data); return; }
            startForm.hidden = true;
            verifyForm.hidden = false;
            $("code").value = "";
            $("code").focus();
            show(fill(msg.sent, { email }), true);
        });
    });

    verifyForm.addEventListener("submit", (event) => {
        event.preventDefault();
        busy(verifyForm, async () => {
            const code = $("code").value.replace(/\\s+/g, "");
            const { ok, data } = await post("/v1/student/verify", { email, code });
            if (!ok) {
                showError(data);
                if (data.error === "code_expired" || data.error === "too_many_attempts") {
                    verifyForm.hidden = true;
                    startForm.hidden = false;
                }
                return;
            }
            verifyForm.hidden = true;
            show(fill(data.status === "active" ? msg.active : msg.granted, { date: date(data.until) }), true);
        });
    });

    $("again").addEventListener("click", () => {
        verifyForm.hidden = true;
        startForm.hidden = false;
        message.textContent = "";
        $("email").focus();
    });
})();
</script>
</body>
</html>
`;

    return new Response(html, {
        headers: {
            "content-type": "text/html; charset=utf-8",
            "cache-control": "no-store",
            "content-security-policy": `default-src 'none'; script-src 'nonce-${nonce}'; style-src 'nonce-${nonce}'; `
                + "connect-src 'self'; img-src 'self'; form-action 'none'; frame-ancestors 'none'; base-uri 'none'",
            "x-content-type-options": "nosniff",
            "referrer-policy": "no-referrer",
            "x-frame-options": "DENY",
        },
    });
}
