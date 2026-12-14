// Netloom licence server - Copyright (C) 2026 Fatih Yenigün. GPL-3.0-or-later.
//
// The little Markdown that PRIVACY.md uses, as HTML for the website: "#" and "##" headings,
// paragraphs, "- " lists (continuation lines indented), **bold**, *italic*, bare https links and
// email addresses. Everything else is escaped text.

import { escapeHtml } from "./layout.ts";

function inline(text: string): string {
    return escapeHtml(text)
        .replace(/\*\*(.+?)\*\*/g, "<strong>$1</strong>")
        .replace(/\*(.+?)\*/g, "<em>$1</em>")
        .replace(/https:\/\/[^\s<]*[^\s<.,;:)]/g, (url) => `<a href="${url}">${url}</a>`)
        .replace(/(^|[\s(])([A-Za-z0-9._%+-]+@[A-Za-z0-9-]+(\.[A-Za-z0-9-]+)*\.[A-Za-z]{2,})/g,
                 (_, before: string, address: string) => `${before}<a href="mailto:${address}">${address}</a>`);
}

export function markdownToHtml(source: string): string {
    const out: string[] = [];

    for (const block of source.replace(/\r\n/g, "\n").trim().split(/\n[ \t]*\n/)) {
        const lines = block.split("\n");
        const first = lines[0];
        const heading = /^(#{1,3}) (.*)$/.exec(first);

        if (heading && lines.length === 1) {
            const level = heading[1].length;
            out.push(`<h${level}>${inline(heading[2])}</h${level}>`);
        } else if (first.startsWith("- ")) {
            const items: string[] = [];

            for (const line of lines) {
                if (line.startsWith("- ")) {
                    items.push(line.slice(2).trim());
                } else {
                    items[items.length - 1] += " " + line.trim();
                }
            }

            out.push(`<ul>${items.map((item) => `<li>${inline(item)}</li>`).join("")}</ul>`);
        } else if (first.trim() !== "---") {
            out.push(`<p>${inline(lines.map((line) => line.trim()).join(" "))}</p>`);
        }
    }

    return out.join("\n");
}
