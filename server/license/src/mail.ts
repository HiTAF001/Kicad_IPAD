// Netloom licence server - Copyright (C) 2026 Seyhan Labs. GPL-3.0-or-later.
//
// Sending the sign-in, student and master-key codes: a mailbox over SMTP (free, e.g. a Gmail
// account with an app password), Resend (HTTP API) or Cloudflare Email Service (binding). Resend
// and Cloudflare need a sender domain verified with the provider; SMTP needs only the mailbox.

import { sendSmtp, workersSocket } from "./smtp.ts";
import type { SocketFactory } from "./smtp.ts";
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
export function mailerFromEnv(env: Env, openSocket: SocketFactory = workersSocket): Mailer | null {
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

    if (provider === "smtp") {
        const user = env.SMTP_USER?.trim();
        const host = env.SMTP_HOST?.trim() || "smtp.gmail.com";

        // Google shows app passwords in groups of four ("abcd efgh ijkl mnop"); the spaces are not
        // part of the password, so a pasted copy still works
        const password = host === "smtp.gmail.com" ? env.SMTP_PASSWORD?.replace(/\s+/g, "") : env.SMTP_PASSWORD;

        if (!user || !password) {
            return null;
        }

        // Gmail sends only as the signed-in mailbox (or its verified aliases)
        const sender = parseFrom(from || user);
        const port = Number.parseInt(env.SMTP_PORT ?? "465", 10);
        const config = { host, port: Number.isFinite(port) ? port : 465,
                         user, password, fromName: sender.name, fromAddress: sender.email };

        return {
            async send(message) {
                await sendSmtp(openSocket, config, message);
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

export type CodePurpose = "app" | "student" | "master";

/** The email with a code, in Turkish or English. */
export function codeMail(lang: "tr" | "en", purpose: CodePurpose, code: string): Omit<MailMessage, "to"> {
    const tr = lang === "tr";
    const texts = {
        app: tr ? ["Netloom giriş kodun", "Netloom'a giriş kodun:"]
            : ["Your Netloom sign-in code", "Your code for signing in to Netloom:"],
        student: tr ? ["Netloom öğrenci doğrulama kodun", "Netloom öğrenci lisansı için doğrulama kodun:"]
            : ["Your Netloom student verification code", "Your code for the Netloom student licence:"],
        master: tr ? ["Netloom anahtar doğrulama kodun", "Netloom anahtarını bu adrese bağlamak için kodun:"]
            : ["Your Netloom key verification code", "Your code for linking the Netloom key to this address:"],
    };
    const [title, lead] = texts[purpose];
    const subject = `${title}: ${code}`;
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
