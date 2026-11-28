// Netloom licence server - Copyright (C) 2026 Seyhan Labs. GPL-3.0-or-later.
//
// Sending the sign-in and student codes: Resend (HTTP API) or Cloudflare Email Service (binding).
// Both need a sender domain that is verified with the provider.

import type { Env } from "./types.ts";

export interface MailMessage {
    to: string;
    subject: string;
    text: string;
    html: string;
}

export interface Mailer {
    send(message: MailMessage): Promise<void>;
}

/** "Netloom <code@example.com>" -> { name: "Netloom", email: "code@example.com" } */
export function parseFrom(from: string): { name: string; email: string } {
    const match = /^\s*(.*?)\s*<([^<>\s]+@[^<>\s]+)>\s*$/.exec(from);

    if (match) {
        return { name: match[1].replace(/^"|"$/g, "") || "Netloom", email: match[2] };
    }

    return { name: "Netloom", email: from.trim() };
}

/** The mailer the vars and secrets ask for, or null when it is not set up. */
export function mailerFromEnv(env: Env): Mailer | null {
    const provider = (env.EMAIL_PROVIDER ?? "resend").trim().toLowerCase();
    const from = env.MAIL_FROM?.trim();

    if (provider === "log") {
        // codes in the log are fine on a developer's machine only
        if (env.DEV_MODE !== "1") {
            return null;
        }

        return {
            async send(message) {
                console.log(`[dev mail] to ${message.to}: ${message.subject}`);
            },
        };
    }

    if (!from) {
        return null;
    }

    if (provider === "resend") {
        const key = env.RESEND_API_KEY;

        if (!key) {
            return null;
        }

        return {
            async send(message) {
                const response = await fetch("https://api.resend.com/emails", {
                    method: "POST",
                    headers: { "authorization": `Bearer ${key}`, "content-type": "application/json" },
                    body: JSON.stringify({ from, to: [message.to], subject: message.subject, text: message.text,
                                           html: message.html }),
                });

                if (!response.ok) {
                    throw new Error(`Resend answered ${response.status}: ${(await response.text()).slice(0, 200)}`);
                }
            },
        };
    }

    if (provider === "cloudflare") {
        const binding = env.EMAIL;

        if (!binding) {
            return null;
        }

        const sender = parseFrom(from);

        return {
            async send(message) {
                await binding.send({ to: message.to, from: sender, subject: message.subject, text: message.text,
                                     html: message.html });
            },
        };
    }

    return null;
}

export type CodePurpose = "app" | "student";

/** The email with a code, in Turkish or English. */
export function codeMail(lang: "tr" | "en", purpose: CodePurpose, code: string): Omit<MailMessage, "to"> {
    const tr = lang === "tr";
    const subject = purpose === "student"
        ? (tr ? `Netloom öğrenci doğrulama kodun: ${code}` : `Your Netloom student verification code: ${code}`)
        : (tr ? `Netloom giriş kodun: ${code}` : `Your Netloom sign-in code: ${code}`);
    const lead = purpose === "student"
        ? (tr ? "Netloom öğrenci lisansı için doğrulama kodun:" : "Your code for the Netloom student licence:")
        : (tr ? "Netloom'a giriş kodun:" : "Your code for signing in to Netloom:");
    const note = tr
        ? "Kod 10 dakika geçerli. Sen istemediysen bu e-postayı yok sayabilirsin."
        : "It expires in 10 minutes. If you did not ask for it, you can ignore this email.";

    const text = `${lead}\n\n${code}\n\n${note}\n\nSeyhan Labs`;
    const html = `<!doctype html><html><body style="font-family:-apple-system,Segoe UI,sans-serif;color:#111">`
        + `<p>${lead}</p>`
        + `<p style="font-size:28px;font-weight:600;letter-spacing:6px;font-family:ui-monospace,Menlo,monospace">${code}</p>`
        + `<p style="color:#555">${note}</p><p style="color:#555">Seyhan Labs</p></body></html>`;

    return { subject, text, html };
}
