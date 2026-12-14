// Netloom licence server - Copyright (C) 2026 Fatih Yenigün. GPL-3.0-or-later.
//
// The two web pages, each in Turkish and English:
//   student: /ogrenci, /student - the student licence, granted only here, never in the app
//            (App Review guideline 3.1.1)
//   master:  /anahtar, /key     - links a master key to an address
// Both prove the address with an emailed code or by signing in with Google or GitHub. Afterwards
// the person signs in to the app with the same address and the licence shows up.

import { LINKS, escapeHtml, href, htmlPage } from "./layout.ts";

export type PageMode = "student" | "master";
export type PagePath = "ogrenci" | "student" | "anahtar" | "key";

export const PAGE_PATHS: Record<PagePath, { mode: PageMode; lang: "tr" | "en" }> = {
    ogrenci: { mode: "student", lang: "tr" },
    student: { mode: "student", lang: "en" },
    anahtar: { mode: "master", lang: "tr" },
    key: { mode: "master", lang: "en" },
};

export interface PageProviders {
    google: boolean;
    github: boolean;
}

export const COMMON = {
    tr: {
        email: "E-posta adresin",
        send: "Kod gönder",
        code: "E-postadaki 6 haneli kod",
        verify: "Doğrula",
        other: "Başka bir adres",
        google: "Google ile devam et",
        github: "GitHub ile devam et",
        or: "ya da e-posta koduyla",
        privacy: "Adresin yalnız lisansın için saklanır. Hesabını {account} sayfasından ya da Netloom "
            + "uygulamasında Pro ekranından silebilirsin.",
        accountLink: "Hesap",
        msg: {
            sent: "Kodu {email} adresine gönderdik. Gelmediyse istenmeyen klasörüne bak.",
            invalid_email: "Bu bir e-posta adresi gibi görünmüyor.",
            cooldown: "Yeni kod için {n} saniye bekle.",
            rate_limited: "Çok fazla istek geldi. Biraz sonra yeniden dene.",
            invalid_code: "Kod yanlış. Kalan deneme: {n}.",
            code_expired: "Kodun süresi doldu; yeni kod iste.",
            too_many_attempts: "Çok fazla yanlış deneme; yeni kod iste.",
            mail_failed: "E-posta gönderilemedi. Biraz sonra yeniden dene.",
            mail_unavailable: "E-posta gönderimi şu an kapalı. Google ya da GitHub ile dene.",
            invalid_ticket: "Giriş tamamlanamadı. Yeniden dene.",
            cancelled: "Giriş iptal edildi.",
            provider_failed: "Bu giriş yolu şu an çalışmıyor. Başka bir yol dene.",
            provider_disabled: "Bu giriş yolu şu an kapalı.",
            email_unverified: "Bu hesabın doğrulanmış bir e-posta adresi yok.",
            error: "Bir şeyler ters gitti. Biraz sonra yeniden dene.",
        },
    },
    en: {
        email: "Your email address",
        send: "Send code",
        code: "6-digit code from the email",
        verify: "Verify",
        other: "Use another address",
        google: "Continue with Google",
        github: "Continue with GitHub",
        or: "or with an email code",
        privacy: "Your address is kept only for your licence. You can delete your account on the {account} "
            + "page or in Netloom, on the Pro screen.",
        accountLink: "Account",
        msg: {
            sent: "We sent the code to {email}. If it does not arrive, look in your spam folder.",
            invalid_email: "That does not look like an email address.",
            cooldown: "Wait {n} seconds for a new code.",
            rate_limited: "Too many requests. Try again a little later.",
            invalid_code: "Wrong code. Tries left: {n}.",
            code_expired: "The code has expired; ask for a new one.",
            too_many_attempts: "Too many wrong tries; ask for a new code.",
            mail_failed: "The email could not be sent. Try again a little later.",
            mail_unavailable: "Sending email is switched off right now. Try Google or GitHub.",
            invalid_ticket: "Signing in was not completed. Try again.",
            cancelled: "Signing in was cancelled.",
            provider_failed: "This way of signing in is not working right now. Try another one.",
            provider_disabled: "This way of signing in is switched off right now.",
            email_unverified: "This account has no verified email address.",
            error: "Something went wrong. Try again a little later.",
        },
    },
};

const MODES = {
    student: {
        tr: {
            title: "Netloom öğrenci lisansı",
            intro: "Okulunun e-posta adresiyle Netloom Pro'yu bir yıl ücretsiz kullan. Öğrenciliğin sürdükçe "
                + "her yıl buradan yenileyebilirsin.",
            hint: "Okul adresi örnekleri: ad@ogr.universite.edu.tr, ad@universite.edu, ad@kolej.ac.uk. Google "
                + "ya da GitHub hesabının doğrulanmış adresi okul adresiyse onunla da olur.",
            email: "Okul e-posta adresin",
            msg: {
                granted: "Öğrenci lisansın {date} tarihine kadar etkin. Netloom'da Pro ekranından {email} ile "
                    + "giriş yap; lisans orada görünür.",
                active: "Öğrenci lisansın zaten {date} tarihine kadar etkin. Bitişine 30 gün kala buradan "
                    + "yenileyebilirsin.",
                not_academic: "Bu adres okul adresi olarak tanınmadı (.edu, .edu.tr, .ac.uk gibi). Okulun "
                    + "başka bir alan adı kullanıyorsa bize bildir.",
                student_limit: "Bu adres öğrenci lisansını en çok verilebilen yıl kadar aldı.",
            },
        },
        en: {
            title: "Netloom student licence",
            intro: "Use Netloom Pro free for a year with your school email address. Renew it here every year "
                + "while you are a student.",
            hint: "School addresses look like name@school.edu, name@uni.edu.tr or name@college.ac.uk. A Google "
                + "or GitHub account works too if its verified address is a school address.",
            email: "Your school email address",
            msg: {
                granted: "Your student licence is active until {date}. In Netloom, sign in on the Pro screen with "
                    + "{email} and the licence shows up there.",
                active: "Your student licence is already active until {date}. You can renew it here in its last "
                    + "30 days.",
                not_academic: "This address is not recognised as a school address (.edu, .edu.tr, .ac.uk ...). "
                    + "If your school uses another domain, let us know.",
                student_limit: "This address has had the student licence for the most years allowed.",
            },
        },
    },
    master: {
        tr: {
            title: "Netloom master anahtarı",
            intro: "Master anahtarını bir e-posta adresine bağla: Netloom'un bütün özellikleri, sonradan "
                + "gelecek Pro özellikleri de, süresiz açılır. Anahtar ilk bağlandığı adrese aittir.",
            hint: "Anahtar NLM-XXXXX-XXXXX-XXXXX-XXXXX-XXXXX biçiminde; büyük-küçük harf ve tireler önemli değil.",
            email: "E-posta adresin",
            msg: {
                bound: "Anahtar {email} adresine bağlandı. Netloom'da Pro ekranından bu adresle giriş yap; "
                    + "bütün özellikler açılır.",
                already: "Anahtar zaten {email} adresine bağlı. Netloom'da bu adresle giriş yapabilirsin.",
                invalid_key: "Anahtar geçersiz. Yazımını kontrol et.",
                key_revoked: "Bu anahtar iptal edilmiş.",
                key_used: "Bu anahtar başka bir adrese bağlı.",
                key_missing: "Önce anahtarı yaz.",
            },
        },
        en: {
            title: "Netloom master key",
            intro: "Link your master key to an email address: every Netloom feature, including Pro features "
                + "still to come, with no end date. The key belongs to the first address it is linked to.",
            hint: "Keys look like NLM-XXXXX-XXXXX-XXXXX-XXXXX-XXXXX; case and dashes do not matter.",
            email: "Your email address",
            msg: {
                bound: "The key is now linked to {email}. In Netloom, sign in on the Pro screen with this "
                    + "address and every feature opens.",
                already: "The key is already linked to {email}. You can sign in to Netloom with that address.",
                invalid_key: "The key is not valid. Check how it is written.",
                key_revoked: "This key has been revoked.",
                key_used: "This key is linked to another address.",
                key_missing: "Type the key first.",
            },
        },
    },
};

const KEY_LABEL = { tr: "Master anahtar", en: "Master key" };

// The page script. Plain JavaScript with no ${} inside, so String.raw keeps it as written.
const SCRIPT = String.raw`
(() => {
    const cfg = JSON.parse(document.getElementById("netloom-config").textContent);
    const msg = cfg.msg;
    const $ = (id) => document.getElementById(id);
    const startForm = $("start"), verifyForm = $("verify"), message = $("message");
    let email = "";

    const store = {
        get: (k) => { try { return sessionStorage.getItem(k); } catch { return null; } },
        set: (k, v) => { try { sessionStorage.setItem(k, v); } catch {} },
        del: (k) => { try { sessionStorage.removeItem(k); } catch {} },
    };
    const fill = (text, values) => text.replace(/\{(\w+)\}/g, (_, k) => String(values[k] ?? ""));
    const date = (seconds) => new Date(seconds * 1000).toLocaleDateString(cfg.lang,
        { year: "numeric", month: "long", day: "numeric" });
    const show = (text, ok) => { message.textContent = text; message.className = "message " + (ok ? "ok" : "bad"); };
    const b64url = (bytes) => btoa(String.fromCharCode(...bytes)).replace(/\+/g, "-").replace(/\//g, "_")
        .replace(/=+$/, "");
    const keyValue = () => (cfg.mode === "master" ? $("key").value.trim() : "");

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

    function finished(data) {
        startForm.hidden = true;
        verifyForm.hidden = true;
        const social = $("social");
        if (social) { social.hidden = true; }
        const keyBox = $("keybox");
        if (keyBox) { keyBox.hidden = true; }
        const text = cfg.mode === "student" ? (data.status === "active" ? msg.active : msg.granted)
            : (data.status === "already" ? msg.already : msg.bound);
        show(fill(text, { date: data.until ? date(data.until) : "", email: data.email ?? email }), true);
    }

    async function busy(buttons, work) {
        buttons.forEach((b) => { b.disabled = true; });
        try { await work(); } catch { show(msg.error, false); }
        finally { buttons.forEach((b) => { b.disabled = false; }); }
    }

    startForm.addEventListener("submit", (event) => {
        event.preventDefault();
        busy(startForm.querySelectorAll("button"), async () => {
            if (cfg.mode === "master" && !keyValue()) { show(msg.key_missing, false); return; }
            email = $("email").value.trim();
            const body = { email, lang: cfg.lang };
            if (cfg.mode === "master") { body.key = keyValue(); }
            const { ok, data } = await post(cfg.api.start, body);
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
        busy(verifyForm.querySelectorAll("button"), async () => {
            const body = { email, code: $("code").value.replace(/\s+/g, "") };
            if (cfg.mode === "master") { body.key = keyValue(); }
            const { ok, data } = await post(cfg.api.verify, body);
            if (!ok) {
                showError(data);
                if (data.error === "code_expired" || data.error === "too_many_attempts") {
                    verifyForm.hidden = true;
                    startForm.hidden = false;
                }
                return;
            }
            finished(data);
        });
    });

    $("again").addEventListener("click", () => {
        verifyForm.hidden = true;
        startForm.hidden = false;
        message.textContent = "";
        $("email").focus();
    });

    // Google / GitHub: the verifier stays in this tab; only its hash travels with the sign-in
    document.querySelectorAll("[data-provider]").forEach((button) => {
        button.addEventListener("click", () => busy([button], async () => {
            if (cfg.mode === "master" && !keyValue()) { show(msg.key_missing, false); return; }
            const verifier = b64url(crypto.getRandomValues(new Uint8Array(32)));
            const digest = await crypto.subtle.digest("SHA-256", new TextEncoder().encode(verifier));
            store.set("netloom-verifier", verifier);
            if (cfg.mode === "master") { store.set("netloom-key", keyValue()); }
            location.assign("/v1/oauth/" + button.dataset.provider + "/start?return=" + cfg.path
                            + "&challenge=" + b64url(new Uint8Array(digest)));
        }));
    });

    // back from Google / GitHub: #ticket=... or #error=...
    const back = new URLSearchParams(location.hash.slice(1));
    if (back.has("ticket") || back.has("error")) {
        history.replaceState(null, "", location.pathname);
        const verifier = store.get("netloom-verifier");
        const key = store.get("netloom-key") ?? "";
        store.del("netloom-verifier");
        store.del("netloom-key");

        if (back.has("error")) {
            showError({ error: back.get("error") });
        } else if (!verifier) {
            showError({ error: "invalid_ticket" });
        } else {
            busy([], async () => {
                const body = { ticket: back.get("ticket"), verifier };
                if (cfg.mode === "master") { body.key = key; }
                const { ok, data } = await post(cfg.api.ticket, body);
                if (!ok) { showError(data); return; }
                finished(data);
            });
        }
    }
})();
`;

export function webPage(path: PagePath, providers: PageProviders): Response {
    const { mode, lang } = PAGE_PATHS[path];
    const c = COMMON[lang];
    const m = MODES[mode][lang];
    const e = escapeHtml;
    const api = mode === "student"
        ? { start: "/v1/student/start", verify: "/v1/student/verify", ticket: "/v1/student/ticket" }
        : { start: "/v1/master/start", verify: "/v1/master/verify", ticket: "/v1/master/ticket" };
    const config = { mode, lang, path, api, msg: { ...c.msg, ...m.msg } };

    const social = providers.google || providers.github
        ? `<div id="social">`
          + (providers.google ? `<button type="button" class="alt wide" data-provider="google">${e(c.google)}</button>` : "")
          + (providers.github ? `<button type="button" class="alt wide" data-provider="github">${e(c.github)}</button>` : "")
          + `<p class="muted or">${e(c.or)}</p></div>`
        : "";
    const keyBox = mode === "master"
        ? `<div id="keybox"><label for="key">${e(KEY_LABEL[lang])}</label>`
          + `<input id="key" class="mono" autocomplete="off" autocapitalize="characters" spellcheck="false" `
          + `maxlength="80" placeholder="NLM-XXXXX-XXXXX-XXXXX-XXXXX-XXXXX"></div>`
        : "";
    const [before, after] = c.privacy.split("{account}");
    const privacy = `${e(before)}<a href="${href("account", lang)}">${e(c.accountLink)}</a>${e(after)}`;

    const body = `<div class="card">
<h1>${e(m.title)}</h1>
<p>${e(m.intro)}</p>
<p class="muted">${e(m.hint)}</p>
${keyBox}
${social}
<form id="start" novalidate>
<label for="email">${e(m.email)}</label>
<input id="email" type="email" autocomplete="email" inputmode="email" maxlength="254" required>
<button type="submit">${e(c.send)}</button>
</form>
<form id="verify" hidden novalidate>
<label for="code">${e(c.code)}</label>
<input id="code" class="mono code" inputmode="numeric" autocomplete="one-time-code" maxlength="6" pattern="[0-9]{6}" required>
<button type="submit">${e(c.verify)}</button><button type="button" class="link" id="again">${e(c.other)}</button>
</form>
<p id="message" class="message" role="status" aria-live="polite"></p>
<p class="muted">${privacy}</p>
</div>`;

    return htmlPage({
        lang,
        title: m.title,
        current: mode === "student" ? "student" : undefined,
        alternate: mode === "student" ? LINKS.student : LINKS.key,
        width: "narrow",
        body,
        script: SCRIPT,
        config,
        index: false,
    });
}

/** Landing page when a provider sends someone back with a sign-in that has expired. */
export function expiredPage(): Response {
    const html = `<!doctype html><html lang="tr"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1"><meta name="robots" content="noindex">
<title>Netloom</title></head><body style="font-family:-apple-system,Segoe UI,sans-serif;max-width:30rem;margin:3rem auto;padding:0 1rem">
<p>Bu giriş bağlantısının süresi doldu. Netloom'a dönüp yeniden dene.</p>
<p>This sign-in link has expired. Go back to Netloom and try again.</p></body></html>`;

    return new Response(html, {
        status: 400,
        headers: { "content-type": "text/html; charset=utf-8", "cache-control": "no-store",
                   "content-security-policy": "default-src 'none'; frame-ancestors 'none'",
                   "referrer-policy": "no-referrer" },
    });
}
