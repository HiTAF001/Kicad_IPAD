// Netloom licence server - Copyright (C) 2026 Fatih Yenigün. GPL-3.0-or-later.
//
// Which email domains count as schools for the free student licence.

/** "a.com, b.org" -> ["a.com", "b.org"] */
export function parseDomainList(text: string | undefined): string[] {
    return (text ?? "").split(",").map((d) => d.trim().toLowerCase().replace(/^@/, "")).filter(Boolean);
}

function matches(domain: string, list: string[]): boolean {
    return list.some((d) => domain === d || domain.endsWith("." + d));
}

/**
 * True for school domains: <school>.edu (United States), <school>.edu.<cc> (edu.tr, edu.au, ...)
 * and <school>.ac.<cc> (ac.uk, ac.jp, ...), plus `extra`; never for `blocked`. Schools under
 * other names (many in Europe) are added through ACADEMIC_EXTRA.
 */
export function isAcademicDomain(domain: string, extra: string[] = [], blocked: string[] = []): boolean {
    const d = domain.trim().toLowerCase().replace(/\.$/, "");

    if (!d || matches(d, blocked)) {
        return false;
    }

    if (matches(d, extra)) {
        return true;
    }

    const labels = d.split(".");

    if (labels.some((l) => l.length === 0)) {
        return false;
    }

    const tld = labels[labels.length - 1];

    if (tld === "edu") {
        return labels.length >= 2;
    }

    if (labels.length >= 3 && /^[a-z]{2}$/.test(tld)) {
        const second = labels[labels.length - 2];
        return second === "edu" || second === "ac";
    }

    return false;
}
