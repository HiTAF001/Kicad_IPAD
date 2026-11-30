// Netloom licence server - Copyright (C) 2026 Seyhan Labs. GPL-3.0-or-later.
//
// The website, in Turkish and English: home, pricing, the account page (sign in, plan, devices,
// buying Pro, deleting the account), terms of sale, refunds, privacy (PRIVACY.md) and contact.
// The account page uses the same sign-in and sessions as the app; the session lives in the
// browser's localStorage. The app itself never links here (App Review guideline 3.1.1).

import { LINKS, OPERATOR, escapeHtml, href, htmlPage } from "./layout.ts";
import type { Lang, LinkName, PagePair } from "./layout.ts";
import { markdownToHtml } from "./markdown.ts";
import { COMMON } from "./pages.ts";
import { PRIVACY_MD } from "./privacy-text.ts";

export type SitePage = "home" | "pricing" | "account" | "terms" | "refunds" | "privacy" | "contact";

/** Path (no leading slash) -> page; "" picks the language from Accept-Language. */
export const SITE_PATHS: Record<string, { page: SitePage; lang: Lang | null }> = {
    "": { page: "home", lang: null },
    tr: { page: "home", lang: "tr" },
    en: { page: "home", lang: "en" },
    fiyat: { page: "pricing", lang: "tr" },
    pricing: { page: "pricing", lang: "en" },
    hesap: { page: "account", lang: "tr" },
    account: { page: "account", lang: "en" },
    kosullar: { page: "terms", lang: "tr" },
    terms: { page: "terms", lang: "en" },
    iade: { page: "refunds", lang: "tr" },
    refunds: { page: "refunds", lang: "en" },
    gizlilik: { page: "privacy", lang: "tr" },
    privacy: { page: "privacy", lang: "en" },
    iletisim: { page: "contact", lang: "tr" },
    contact: { page: "contact", lang: "en" },
};

const PAGE_LINK: Record<SitePage, LinkName> = {
    home: "home", pricing: "pricing", account: "account", terms: "terms", refunds: "refunds", privacy: "privacy",
    contact: "contact",
};

export interface SiteContext {
    google: boolean;
    github: boolean;
    /** the merchant of record when sales are open, else null */
    merchant: string | null;
}

export const PRO_PRICE = { tr: "24,99 USD", en: "US$24.99" };
export const CONTACT_EMAIL = "seyhanlabs@gmail.com";
const ISSUES = "https://github.com/HiTAF001/Kicad_IPAD/issues";
const RELEASES = "https://github.com/HiTAF001/Kicad_IPAD/releases";
const INSTALL = "https://github.com/HiTAF001/Kicad_IPAD#ipade-kurulum-mac-gerekmez";
const UPDATED = { tr: "Son güncelleme: 29 Kasım 2026", en: "Last updated: 29 November 2026" };

const e = escapeHtml;
const mail = `<a href="mailto:${CONTACT_EMAIL}">${CONTACT_EMAIL}</a>`;
const link = (name: LinkName, lang: Lang, text: string) => `<a href="${href(name, lang)}">${e(text)}</a>`;

export function sitePage(path: string, acceptLanguage: string, ctx: SiteContext): Response {
    const entry = SITE_PATHS[path];
    const lang: Lang = entry.lang ?? (acceptLanguage.trim().toLowerCase().startsWith("tr") ? "tr" : "en");
    const alternate: PagePair = LINKS[PAGE_LINK[entry.page]];
    const auto = entry.lang === null ? { vary: "accept-language" } : undefined;

    switch (entry.page) {
    case "home":
        return htmlPage({ ...home(lang, ctx), lang, alternate, extraHeaders: auto });
    case "pricing":
        return htmlPage({ ...pricing(lang, ctx), lang, alternate, current: "pricing" });
    case "account":
        return htmlPage({ ...account(lang, ctx), lang, alternate, current: "account", width: "narrow", index: false });
    case "terms":
        return htmlPage({ ...terms(lang, ctx), lang, alternate, width: "prose" });
    case "refunds":
        return htmlPage({ ...refunds(lang), lang, alternate, width: "prose" });
    case "privacy":
        return htmlPage({ ...privacy(lang), lang, alternate, width: "prose" });
    case "contact":
        return htmlPage({ ...contact(lang), lang, alternate, width: "prose" });
    }
}

interface Content {
    title: string;
    description?: string;
    body: string;
    script?: string;
    config?: unknown;
}

// MARK: - Home

function home(lang: Lang, ctx: SiteContext): Content {
    const tr = lang === "tr";
    const features = tr ? [
        ["Kartlar", ["KiCad renkleri, katman sırası ve yazı tipi; katman paneli ve alttan görünüm",
                     "Pad, via, iz, footprint ya da bölgeye dokun, ayrıntısını gör; bütün bir neti vurgula",
                     "Footprint ve net ara, mesafe ölç; bağlanmamış bağlantılar her düzenlemede güncellenir"]],
        ["Düzenleme", ["Footprint taşı, döndür, sil; referans, değer, iz genişliği ve via boyutunu değiştir",
                       "Apple Pencil'la iz ve via çiz: bakıra yapışan 45° parçalar, katman değişince otomatik via, "
                       + "iki neti kısa devre yapan iz yok",
                       "Sınırsız geri al ve yinele; dosyanın üzerine ya da kopya olarak kaydet"]],
        ["Denetim ve üretim", ["Proje dosyasındaki kurallarla tasarım kuralı denetimi (DRC); bulguya dokun, oraya git",
                               "Gerber X2, Excellon delik, BOM ve dizgi (pick-and-place) dosyaları tek ZIP'te",
                               "Her CAD aracının Gerber dosyaları için katman katman görüntüleyici"]],
        ["Şemalar", ["Hiyerarşik sayfalar; netler KiCad'in kurallarıyla çıkarılır, bir neti sayfalar arasında izle",
                     "Sembol, etiket ve telleri taşı, döndür, aynala, sil; referans ve değeri değiştir",
                     "Kartı şemadan güncelle; eksik footprint'ler kütüphane klasöründen gelir"]],
        ["Yeni kartlar", ["Dış hatlı 2, 4 ya da 6 katmanlı yeni kart başlat",
                          "Footprint kütüphanesinden önizlemeyle seçip yerleştir"]],
        ["Dosyaların senin", ["Dosyalar cihazında ya da seçtiğin depolamada kalır (iCloud Drive, OneDrive ...)",
                              "Hesap, reklam, takip ve internet erişimi yok",
                              "11 dil: Türkçe, İngilizce, Almanca, Fransızca, İspanyolca, İtalyanca, Fince, Rusça, "
                              + "Japonca, Korece, Çince"]],
    ] : [
        ["Boards", ["KiCad colours, layer order and stroke font; layer panel and a view from the bottom",
                    "Tap any pad, via, track, footprint or zone for its details; highlight a whole net",
                    "Search footprints and nets, measure distances; the ratsnest updates after every edit"]],
        ["Editing", ["Move, rotate and delete footprints; change reference, value, track width and via size",
                     "Draw tracks and vias with Apple Pencil: clean 45° segments that snap to copper, automatic vias "
                     + "on layer changes, and no track that would short two nets",
                     "Unlimited undo and redo; save in place or save a copy"]],
        ["Check and manufacture", ["Design rule check with the project's own rules; tap a finding to jump to it",
                                   "Gerber X2, Excellon drill, BOM and pick-and-place files in one ZIP",
                                   "A layer-by-layer viewer for Gerber files from any CAD tool"]],
        ["Schematics", ["Hierarchical sheets, nets worked out by KiCad's rules, follow a net across sheets",
                        "Move, rotate, mirror and delete symbols, labels and wires; change reference and value",
                        "Update the board from the schematic, with missing footprints from your library folder"]],
        ["New boards", ["Start a 2, 4 or 6 layer board with an outline",
                        "Pick footprints from a footprint library with a preview and place them"]],
        ["Your files stay yours", ["Files stay on your device or in the storage you choose (iCloud Drive, OneDrive ...)",
                                   "No account, no ads, no tracking, no network access",
                                   "11 languages: English, Turkish, German, French, Spanish, Italian, Finnish, Russian, "
                                   + "Japanese, Korean and Chinese"]],
    ];
    const cards = (features as [string, string[]][]).map(([title, items]) => `<div class="card"><h3>${e(title)}</h3>`
        + `<ul>${items.map((item) => `<li>${e(item)}</li>`).join("")}</ul></div>`).join("\n");

    const body = tr ? `<section class="hero">
<div>
<h1>KiCad kartların ve şemaların, iPad'de</h1>
<p class="lead">Netloom, KiCad baskılı devre kartlarını ve şemalarını iPad'de açar, denetler ve düzenler.
Değiştirmediğin her şey bayt bayt korunur; dosyalar doğrudan masaüstüne geri döner.</p>
<p><a class="button" href="${RELEASES}">iPad sürümünü indir</a> <a class="button alt" href="${href("pricing", lang)}">Ücretsiz ve Pro</a></p>
<p class="muted">App Store sürümü hazırlanıyor. Şimdilik GitHub'daki sürümü Sideloadly ya da AltStore ile
yükleyebilirsin; <a href="${INSTALL}">adımlar burada</a>.</p>
</div>
<figure><img src="/img/board.jpg" width="1200" height="832" alt="Netloom'da açık bir KiCad kartı"></figure>
</section>
<h2>Neler yapabilirsin</h2>
<div class="grid">
${cards}
</div>
<h2>iPad'de</h2>
<div class="shots">
<figure><img src="/img/route.jpg" width="720" height="960" alt="Apple Pencil'la iz çizme" loading="lazy"><figcaption>Apple Pencil'la iz çizme</figcaption></figure>
<figure><img src="/img/drc.jpg" width="720" height="960" alt="Tasarım kuralı denetimi" loading="lazy"><figcaption>Tasarım kuralı denetimi</figcaption></figure>
<figure><img src="/img/schematic.jpg" width="720" height="960" alt="Şema görünümü" loading="lazy"><figcaption>Şema ve netleri</figcaption></figure>
</div>
<h2>Ücretsiz, Pro ve öğrenciler</h2>
<div class="grid">
<div class="card"><h3>Ücretsiz</h3><p>Yukarıdakilerin hepsi. Süresiz, hesapsız.</p></div>
<div class="card"><h3>Pro</h3><p>KiCad'de olmayan ek özellikler. İlki hazırlanıyor: bir datasheet'ten sembol ve footprint
üretmek. Tek seferlik ${e(PRO_PRICE.tr)}, süresiz; abonelik yok.</p></div>
<div class="card"><h3>Öğrenciler</h3><p>Okul e-posta adresinle Pro ücretsiz; öğrenciliğin sürdükçe her yıl
yenilersin.</p></div>
</div>
<p>${link("pricing", lang, "Ayrıntılar ve fiyat")} · ${link("student", lang, "Öğrenci lisansı")} · ${link("account", lang, "Hesap aç")}</p>
<p class="muted small">KiCad, LF Projects, LLC'nin tescilli markasıdır. Netloom, KiCad projesiyle bağlantılı değildir ve
KiCad projesi tarafından desteklenmez. Ekran görüntülerindeki kart ve şema, KiCad'in demo projelerinden
pic_programmer'dır (CC BY-SA 4.0).</p>` : `<section class="hero">
<div>
<h1>Your KiCad boards and schematics, on iPad</h1>
<p class="lead">Netloom opens, checks and edits KiCad printed circuit boards and schematics on iPad. Everything
you do not change is kept byte for byte, so the files go straight back to the desktop.</p>
<p><a class="button" href="${RELEASES}">Download for iPad</a> <a class="button alt" href="${href("pricing", lang)}">Free and Pro</a></p>
<p class="muted">The App Store version is on its way. Until then you can install the version on GitHub with
Sideloadly or AltStore; <a href="${INSTALL}">the steps are here</a> (in Turkish).</p>
</div>
<figure><img src="/img/board.jpg" width="1200" height="832" alt="A KiCad board open in Netloom"></figure>
</section>
<h2>What you can do</h2>
<div class="grid">
${cards}
</div>
<h2>On iPad</h2>
<div class="shots">
<figure><img src="/img/route.jpg" width="720" height="960" alt="Drawing a track with Apple Pencil" loading="lazy"><figcaption>Drawing tracks with Apple Pencil</figcaption></figure>
<figure><img src="/img/drc.jpg" width="720" height="960" alt="Design rule check" loading="lazy"><figcaption>Design rule check</figcaption></figure>
<figure><img src="/img/schematic.jpg" width="720" height="960" alt="Schematic view" loading="lazy"><figcaption>A schematic and its nets</figcaption></figure>
</div>
<h2>Free, Pro and students</h2>
<div class="grid">
<div class="card"><h3>Free</h3><p>Everything above. No end date, no account.</p></div>
<div class="card"><h3>Pro</h3><p>Extra features KiCad does not have. The first one is in the works: making a
symbol and footprint from a datasheet. One-time ${e(PRO_PRICE.en)}, no end date; no subscription.</p></div>
<div class="card"><h3>Students</h3><p>Pro free with your school email address; renew it every year while you
study.</p></div>
</div>
<p>${link("pricing", lang, "Details and price")} · ${link("student", lang, "Student licence")} · ${link("account", lang, "Open an account")}</p>
<p class="muted small">KiCad is a registered trademark of LF Projects, LLC. Netloom is not affiliated with or
endorsed by the KiCad project. The board and schematic in the screenshots are pic_programmer from KiCad's
demo projects (CC BY-SA 4.0).</p>`;

    return {
        title: tr ? "Netloom: iPad'de KiCad kartları ve şemaları" : "Netloom: KiCad boards and schematics on iPad",
        description: tr ? "KiCad kartlarını ve şemalarını iPad'de aç, denetle, düzenle ve üretime gönder."
            : "Open, check and edit KiCad boards and schematics on iPad, and send them to the fab.",
        body,
    };
}

// MARK: - Pricing

function merchantSentence(lang: Lang, ctx: SiteContext): string {
    if (ctx.merchant) {
        return lang === "tr"
            ? `Ödemeyi kayıtlı satıcımız (merchant of record) ${e(ctx.merchant)} alır; faturayı o keser.`
            : `Payments are taken by ${e(ctx.merchant)}, our merchant of record, which also issues the invoice.`;
    }

    return lang === "tr"
        ? "Ödemeler, kayıtlı satıcı (merchant of record) olarak çalışan bir ödeme sağlayıcısıyla alınacak; adı, "
          + "satış başladığında burada ve satış koşullarında yazacak."
        : "Payments will be taken by a payment provider acting as the merchant of record; it will be named here and "
          + "in the terms of sale when sales open.";
}

function pricing(lang: Lang, ctx: SiteContext): Content {
    const tr = lang === "tr";
    const sales = ctx.merchant !== null;
    const buy = sales
        ? `<a class="button" href="${href("account", lang)}?buy=1">${tr ? "Satın al" : "Buy"}</a>`
        : `<p class="muted">${tr ? "Satış, ilk Pro özelliğiyle birlikte açılacak." : "Sales open with the first Pro feature."}</p>`;

    const body = tr ? `<h1>Fiyat</h1>
<p class="lead">Netloom'un KiCad dosyalarıyla yaptığı her şey ücretsiz. Pro, bunun üstüne gelen ek özellikler için.</p>
<div class="plans">
<div class="card plan"><h2>Ücretsiz</h2><p class="price">0 USD</p>
<ul><li>Kartları ve şemaları açma, düzenleme, DRC, Gerber ve BOM çıktısı, yeni kart: uygulamanın bugün yaptığı her şey</li>
<li>Hesap gerekmez</li><li>Süresiz</li></ul>
<a class="button alt" href="${RELEASES}">iPad sürümü</a></div>
<div class="card plan featured"><h2>Pro</h2><p class="price">${e(PRO_PRICE.tr)} <small>tek seferlik</small></p>
<ul><li>Ücretsiz sürümdeki her şey</li><li>Pro özellikleri, sonradan eklenenler de</li>
<li>Bir kez öde, süresiz kullan; abonelik yok</li><li>Hesabınla giriş yaptığın bütün iPad'lerde</li>
<li>14 gün içinde sebep sorulmadan iade</li></ul>
${buy}</div>
<div class="card plan"><h2>Öğrenciler</h2><p class="price">0 USD</p>
<ul><li>Pro'nun tamamı</li><li>Okul e-posta adresinle (ör. .edu, .edu.tr, .ac.uk)</li>
<li>Bir yıllık; öğrenciliğin sürdükçe her yıl yenilenir</li></ul>
<a class="button alt" href="${href("student", lang)}">Öğrenci lisansını al</a></div>
</div>
<p class="note">Fiyat ABD doları cinsindendir; ülkene göre KDV ya da satış vergisi ödeme sayfasında eklenebilir.
${merchantSentence(lang, ctx)}</p>
<div class="faq">
<h2>Sık sorulanlar</h2>
<h3>Pro için hesap gerekir mi?</h3>
<p>Bu siteden alırken evet: Pro, hesabının e-posta adresine bağlanır. Hesap açmak bir dakika sürer; şifre yok,
adresine gelen kodla girersin. Ücretsiz özellikler için hesap gerekmez.</p>
<h3>Pro'yu iPad'de nasıl kullanırım?</h3>
<p>Netloom'da aynı e-posta adresiyle giriş yaparsın, Pro açılır. Lisans iPad'inde çevrimdışı denetlenir ve
internete bağlandıkça kendiliğinden yenilenir.</p>
<h3>Kaç cihazda kullanabilirim?</h3>
<p>Hesabınla giriş yaptığın her yerde. Aynı anda en çok 10 cihaz ya da tarayıcıda oturum açık kalabilir;
${link("account", lang, "Hesap")} sayfasından hangilerinin açık olduğunu görür, istediğinden çıkış yaptırırsın.</p>
<h3>Beğenmezsem?</h3>
<p>Satın aldıktan sonraki 14 gün içinde sebep sormadan paranı iade ederiz. Ayrıntılar: ${link("refunds", lang, "İade politikası")}.</p>
</div>` : `<h1>Pricing</h1>
<p class="lead">Everything Netloom does with KiCad files is free. Pro is for the extra features on top.</p>
<div class="plans">
<div class="card plan"><h2>Free</h2><p class="price">US$0</p>
<ul><li>Opening and editing boards and schematics, DRC, Gerber and BOM output, new boards: everything the app does today</li>
<li>No account needed</li><li>No end date</li></ul>
<a class="button alt" href="${RELEASES}">Get it for iPad</a></div>
<div class="card plan featured"><h2>Pro</h2><p class="price">${e(PRO_PRICE.en)} <small>one-time</small></p>
<ul><li>Everything in the free version</li><li>Pro features, including those added later</li>
<li>Pay once, use it with no end date; no subscription</li><li>On every iPad you sign in to with your account</li>
<li>Refund within 14 days, no questions asked</li></ul>
${buy}</div>
<div class="card plan"><h2>Students</h2><p class="price">US$0</p>
<ul><li>All of Pro</li><li>With your school email address (e.g. .edu, .edu.tr, .ac.uk)</li>
<li>For a year; renew it every year while you study</li></ul>
<a class="button alt" href="${href("student", lang)}">Get the student licence</a></div>
</div>
<p class="note">Prices are in US dollars; VAT or sales tax may be added at checkout, depending on your country.
${merchantSentence(lang, ctx)}</p>
<div class="faq">
<h2>Questions</h2>
<h3>Do I need an account for Pro?</h3>
<p>When you buy it here, yes: Pro is tied to your account's email address. Opening an account takes a minute;
there is no password, you sign in with a code sent to your address. The free features need no account.</p>
<h3>How do I use Pro on my iPad?</h3>
<p>Sign in to Netloom with the same email address and Pro opens. The licence is checked offline on your iPad
and renews itself whenever you are online.</p>
<h3>On how many devices?</h3>
<p>Wherever you sign in with your account. Up to 10 devices or browsers can stay signed in at the same time;
the ${link("account", lang, "account")} page shows which ones and signs out the ones you choose.</p>
<h3>What if I do not like it?</h3>
<p>Within 14 days of buying, we refund you, no questions asked. Details: ${link("refunds", lang, "refund policy")}.</p>
</div>`;

    return {
        title: tr ? "Fiyat: Netloom" : "Pricing: Netloom",
        description: tr ? `Netloom ücretsiz; Pro tek seferlik ${PRO_PRICE.tr}, öğrencilere ücretsiz.`
            : `Netloom is free; Pro is a one-time ${PRO_PRICE.en}, free for students.`,
        body,
    };
}

// MARK: - Account

const ACCOUNT_TEXT = {
    tr: {
        title: "Netloom hesabı",
        signInTitle: "Giriş yap ya da hesap aç",
        intro: "Hesap yalnız Netloom Pro, öğrenci lisansı ve master anahtarlar için; ücretsiz özellikler için "
            + "gerekmez. Şifre yok: e-posta adresine gelen kodla girersin. Hesabın yoksa ilk girişte açılır.",
        loading: "Yükleniyor…",
        yours: "Hesabın",
        email: "E-posta",
        plan: "Plan",
        since: "Açılış",
        appHint: "Netloom uygulamasında aynı adresle giriş yaptığında planın orada da açılır.",
        buyText: `Pro: tek seferlik ${PRO_PRICE.tr}, süresiz, abonelik yok.`,
        buyButton: "Pro'yu satın al",
        salesClosed: "Pro satışı henüz açık değil; ilk Pro özelliğiyle birlikte açılacak.",
        student: "Öğrenci misin? Pro'yu okul adresinle ücretsiz al",
        key: "Master anahtarın varsa bu adrese bağla",
        orders: "Web siparişlerin",
        devices: "Giriş yapılan cihazlar",
        devicesHint: "Bu hesapla Netloom'a ya da bu siteye giriş yapılan yerler. Tanımadığın birini görürsen çıkış "
            + "yaptır.",
        session: "Oturum ve hesap",
        logout: "Bu tarayıcıda çıkış yap",
        deleteTitle: "Hesabı sil",
        deleteText: "E-posta adresin, oturumların ve hesapla gelen lisanslar (bu siteden alınan Pro dahil) hemen "
            + "silinir; bağladığın master anahtar serbest kalır. Geri alınamaz.",
        deleteButton: "Hesabı sil",
        deleteConfirm: "Emin misin? Hesabın ve hesaptaki lisanslar silinecek.",
        deleteYes: "Evet, hesabımı sil",
        cancel: "Vazgeç",
        msg: {
            plan_free: "Ücretsiz",
            plan_pro: "Pro (süresiz)",
            plan_student: "Öğrenci lisansı ({date} tarihine kadar)",
            plan_master: "Master (bütün özellikler, süresiz)",
            source_web: "Pro'yu bu siteden satın aldın.",
            source_gift: "Pro sana Seyhan Labs tarafından verildi.",
            order_line: "{id}: {date}, {status}",
            order_paid: "ödendi",
            order_refunded: "iade edildi",
            device_unknown: "Adsız cihaz",
            device_current: "Bu tarayıcı",
            device_used: "Son kullanım: {date}",
            sign_out: "Çıkış yap",
            sign_out_device: "Çıkış yaptır",
            signed_out: "Çıkış yaptın.",
            deleted: "Hesabın silindi.",
            purchase_wait: "Teşekkürler! Ödemen onaylanınca Pro hesabında açılır; bu birkaç saniye sürebilir.",
            purchase_done: "Pro hesabında açık. Netloom'da {email} ile giriş yaptığında orada da açılır.",
            purchase_slow: "Ödeme onayı henüz gelmedi. Birkaç dakika sonra bu sayfayı yenile; Pro yine görünmezse "
                + "bize yaz.",
            purchase_cancelled: "Ödeme iptal edildi; senden ücret alınmadı.",
            sales_closed: "Pro satışı henüz açık değil.",
            already_pro: "Hesabında Pro zaten açık.",
            checkout_failed: "Ödeme sayfası açılamadı. Biraz sonra yeniden dene.",
            unauthorized: "Oturumun sona ermiş; yeniden giriş yap.",
        },
    },
    en: {
        title: "Your Netloom account",
        signInTitle: "Sign in or open an account",
        intro: "An account is only for Netloom Pro, the student licence and master keys; the free features need "
            + "none. There is no password: you sign in with a code sent to your email address. If you have no "
            + "account yet, the first sign-in opens one.",
        loading: "Loading…",
        yours: "Your account",
        email: "Email",
        plan: "Plan",
        since: "Opened",
        appHint: "When you sign in to the Netloom app with the same address, your plan opens there too.",
        buyText: `Pro: a one-time ${PRO_PRICE.en}, no end date, no subscription.`,
        buyButton: "Buy Pro",
        salesClosed: "Pro is not on sale yet; sales open with the first Pro feature.",
        student: "A student? Get Pro free with your school address",
        key: "Have a master key? Link it to this address",
        orders: "Your web orders",
        devices: "Signed-in devices",
        devicesHint: "Where this account is signed in to Netloom or to this website. If you see one you do not "
            + "know, sign it out.",
        session: "Session and account",
        logout: "Sign out in this browser",
        deleteTitle: "Delete account",
        deleteText: "Your email address, sessions and the licences that came through the account (including Pro "
            + "bought here) are deleted at once; a master key you linked is released. This cannot be undone.",
        deleteButton: "Delete account",
        deleteConfirm: "Are you sure? Your account and its licences will be deleted.",
        deleteYes: "Yes, delete my account",
        cancel: "Cancel",
        msg: {
            plan_free: "Free",
            plan_pro: "Pro (no end date)",
            plan_student: "Student licence (until {date})",
            plan_master: "Master (every feature, no end date)",
            source_web: "You bought Pro on this website.",
            source_gift: "Pro was given to you by Seyhan Labs.",
            order_line: "{id}: {date}, {status}",
            order_paid: "paid",
            order_refunded: "refunded",
            device_unknown: "Unnamed device",
            device_current: "This browser",
            device_used: "Last used: {date}",
            sign_out: "Sign out",
            sign_out_device: "Sign out",
            signed_out: "You are signed out.",
            deleted: "Your account has been deleted.",
            purchase_wait: "Thank you! Pro opens in your account once the payment is confirmed; that can take a few "
                + "seconds.",
            purchase_done: "Pro is open in your account. Sign in to Netloom with {email} and it opens there too.",
            purchase_slow: "The payment has not been confirmed yet. Reload this page in a few minutes; if Pro still "
                + "does not show, write to us.",
            purchase_cancelled: "The payment was cancelled; you have not been charged.",
            sales_closed: "Pro is not on sale yet.",
            already_pro: "Pro is already open in your account.",
            checkout_failed: "The checkout could not be opened. Try again a little later.",
            unauthorized: "Your session has ended; sign in again.",
        },
    },
};

// The account page script. Plain JavaScript with no ${} inside, so String.raw keeps it as written.
const ACCOUNT_SCRIPT = String.raw`
(() => {
    const cfg = JSON.parse(document.getElementById("netloom-config").textContent);
    const msg = cfg.msg;
    const $ = (id) => document.getElementById(id);
    const area = (name) => ({
        get: (k) => { try { return window[name].getItem(k); } catch { return null; } },
        set: (k, v) => { try { window[name].setItem(k, v); } catch {} },
        del: (k) => { try { window[name].removeItem(k); } catch {} },
    });
    const local = area("localStorage"), tab = area("sessionStorage");
    const SESSION = "netloom-session";
    const fill = (text, values) => text.replace(/\{(\w+)\}/g, (_, k) => String(values[k] ?? ""));
    const date = (seconds) => new Date(seconds * 1000).toLocaleDateString(cfg.lang,
        { year: "numeric", month: "long", day: "numeric" });
    const b64url = (bytes) => btoa(String.fromCharCode(...bytes)).replace(/\+/g, "-").replace(/\//g, "_")
        .replace(/=+$/, "");
    const signInOut = $("signin-message"), accountOut = $("account-message");
    let email = "";
    let account = null;

    function say(element, text, ok) { element.textContent = text; element.className = "message " + (ok ? "ok" : "bad"); }
    function errorText(data) {
        return fill(msg[data.error] ?? msg.error, { n: data.retry_after ?? data.attempts_left ?? "" });
    }
    function note(text) { $("purchase").textContent = text; $("purchase").hidden = !text; }

    async function api(method, path, body) {
        const headers = {};
        const token = local.get(SESSION);
        if (token) { headers.authorization = "Bearer " + token; }
        if (body !== undefined) { headers["content-type"] = "application/json"; }
        const response = await fetch(path, { method, headers,
                                             body: body === undefined ? undefined : JSON.stringify(body) });
        let data = {};
        try { data = await response.json(); } catch {}
        return { ok: response.ok, status: response.status, data };
    }

    async function busy(buttons, out, work) {
        buttons.forEach((b) => { b.disabled = true; });
        try { await work(); } catch { say(out, msg.error, false); }
        finally { buttons.forEach((b) => { b.disabled = false; }); }
    }

    function deviceName() {
        const ua = navigator.userAgent;
        const browser = /Edg\//.test(ua) ? "Edge" : /OPR\//.test(ua) ? "Opera" : /Firefox\//.test(ua) ? "Firefox"
            : /Chrome\//.test(ua) ? "Chrome" : /Safari\//.test(ua) ? "Safari" : "";
        const system = /iPad|iPhone/.test(ua) ? "iOS" : /Android/.test(ua) ? "Android"
            : /Mac OS X/.test(ua) ? "macOS" : /Windows/.test(ua) ? "Windows" : /Linux/.test(ua) ? "Linux" : "";
        const detail = [browser, system].filter(Boolean).join(", ");
        return detail ? "Web · " + detail : "Web";
    }

    function showSignIn() {
        account = null;
        $("loading").hidden = true;
        $("signed").hidden = true;
        $("signin").hidden = false;
        $("start").hidden = false;
        $("verify").hidden = true;
    }

    function planText(a) {
        if (a.plan === "master") { return msg.plan_master; }
        if (a.plan === "pro") { return msg.plan_pro; }
        if (a.plan === "student") { return fill(msg.plan_student, { date: date(a.until) }); }
        return msg.plan_free;
    }

    function render(data) {
        account = data.account;
        const a = account;
        $("loading").hidden = true;
        $("signin").hidden = true;
        $("signed").hidden = false;
        $("email-out").textContent = a.email;
        $("plan-out").textContent = planText(a);
        $("since-out").textContent = date(a.created_at);
        $("plan-note").textContent = a.plan === "pro" ? (a.pro_source === "web" ? msg.source_web : msg.source_gift) : "";
        const canBuy = a.plan === "free" || a.plan === "student";
        $("buy").hidden = !(canBuy && cfg.sales);
        $("sales-closed").hidden = !(canBuy && !cfg.sales);
        $("student-link").hidden = a.plan !== "free";

        const orders = data.orders || [];
        const orderList = $("order-list");
        orderList.replaceChildren();
        orders.forEach((o) => {
            const li = document.createElement("li");
            li.textContent = fill(msg.order_line, { id: o.id, date: date(o.created_at),
                                                   status: msg["order_" + o.status] ?? o.status });
            orderList.append(li);
        });
        $("orders").hidden = orders.length === 0;

        const devices = $("devices");
        devices.replaceChildren();
        (data.sessions || []).forEach((s) => {
            const li = document.createElement("li");
            const text = document.createElement("div");
            const name = document.createElement("strong");
            name.textContent = s.device || msg.device_unknown;
            const when = document.createElement("div");
            when.className = "muted";
            when.textContent = s.current ? msg.device_current : fill(msg.device_used, { date: date(s.last_used_at) });
            text.append(name, when);
            const button = document.createElement("button");
            button.type = "button";
            button.className = "alt";
            button.textContent = s.current ? msg.sign_out : msg.sign_out_device;
            button.addEventListener("click", () => busy([button], accountOut, async () => {
                if (s.current) { await signOut(); return; }
                const { ok, data } = await api("POST", "/v1/account/sessions/revoke", { id: s.id });
                if (!ok && data.error !== "not_found") { say(accountOut, errorText(data), false); return; }
                await load();
            }));
            li.append(text, button);
            devices.append(li);
        });

        if (tab.get("netloom-buy") && cfg.sales && canBuy) {
            tab.del("netloom-buy");
            $("buy-button").focus();
        }
    }

    async function load() {
        if (!local.get(SESSION)) { showSignIn(); return null; }
        const { ok, status, data } = await api("GET", "/v1/account");
        if (status === 401) {
            local.del(SESSION);
            showSignIn();
            if (account) { say(signInOut, msg.unauthorized, false); }
            return null;
        }
        if (!ok) { $("loading").textContent = errorText(data); return null; }
        render(data);
        return data;
    }

    async function signOut() {
        await api("POST", "/v1/account/logout");
        local.del(SESSION);
        note("");
        showSignIn();
        say(signInOut, msg.signed_out, true);
    }

    async function signedIn(data) {
        local.set(SESSION, data.session);
        signInOut.textContent = "";
        await load();
    }

    // MARK: signing in

    $("start").addEventListener("submit", (event) => {
        event.preventDefault();
        busy([...$("start").querySelectorAll("button")], signInOut, async () => {
            email = $("email").value.trim();
            const { ok, data } = await api("POST", "/v1/auth/start", { email, lang: cfg.lang });
            if (!ok) { say(signInOut, errorText(data), false); return; }
            $("start").hidden = true;
            $("verify").hidden = false;
            $("code").value = "";
            $("code").focus();
            say(signInOut, fill(msg.sent, { email }), true);
        });
    });

    $("verify").addEventListener("submit", (event) => {
        event.preventDefault();
        busy([...$("verify").querySelectorAll("button")], signInOut, async () => {
            const code = $("code").value.replace(/\s+/g, "");
            const { ok, data } = await api("POST", "/v1/auth/verify", { email, code, device: deviceName() });
            if (!ok) {
                say(signInOut, errorText(data), false);
                if (data.error === "code_expired" || data.error === "too_many_attempts") {
                    $("verify").hidden = true;
                    $("start").hidden = false;
                }
                return;
            }
            await signedIn(data);
        });
    });

    $("again").addEventListener("click", () => {
        $("verify").hidden = true;
        $("start").hidden = false;
        signInOut.textContent = "";
        $("email").focus();
    });

    // Google / GitHub: the verifier stays in this tab; only its hash travels with the sign-in
    document.querySelectorAll("[data-provider]").forEach((button) => {
        button.addEventListener("click", () => busy([button], signInOut, async () => {
            const verifier = b64url(crypto.getRandomValues(new Uint8Array(32)));
            const digest = await crypto.subtle.digest("SHA-256", new TextEncoder().encode(verifier));
            tab.set("netloom-verifier", verifier);
            location.assign("/v1/oauth/" + button.dataset.provider + "/start?return=" + cfg.path
                            + "&challenge=" + b64url(new Uint8Array(digest)));
        }));
    });

    // MARK: the account

    $("logout").addEventListener("click", () => busy([$("logout")], accountOut, signOut));

    $("delete").addEventListener("click", () => {
        $("delete").hidden = true;
        $("confirm").hidden = false;
    });

    $("delete-no").addEventListener("click", () => {
        $("confirm").hidden = true;
        $("delete").hidden = false;
    });

    $("delete-yes").addEventListener("click", () => busy([$("delete-yes")], accountOut, async () => {
        const { ok, data } = await api("POST", "/v1/account/delete");
        if (!ok) { say(accountOut, errorText(data), false); return; }
        local.del(SESSION);
        note("");
        $("confirm").hidden = true;
        $("delete").hidden = false;
        showSignIn();
        say(signInOut, msg.deleted, true);
    }));

    $("buy-button").addEventListener("click", () => busy([$("buy-button")], accountOut, async () => {
        const { ok, data } = await api("POST", "/v1/checkout", { lang: cfg.lang });
        if (!ok) {
            if (data.error === "already_pro") { await load(); }
            say(accountOut, errorText(data), false);
            return;
        }
        const target = new URL(data.url, location.href);
        if (target.protocol === "https:" || target.origin === location.origin) { location.assign(target.href); }
    }));

    // MARK: start

    async function waitForPro() {
        note(msg.purchase_wait);
        for (let i = 0; i < 20; i++) {
            const data = await load();
            if (!data) { note(""); return; }
            if (data.account.plan === "pro" || data.account.plan === "master") {
                note(fill(msg.purchase_done, { email: data.account.email }));
                return;
            }
            await new Promise((resolve) => setTimeout(resolve, 3000));
        }
        note(msg.purchase_slow);
    }

    const query = new URLSearchParams(location.search);
    const purchase = query.get("purchase");
    if (query.has("buy")) { tab.set("netloom-buy", "1"); }
    if (query.has("buy") || purchase) { history.replaceState(null, "", location.pathname); }

    // back from Google / GitHub: #ticket=... or #error=...
    const back = new URLSearchParams(location.hash.slice(1));
    if (back.has("ticket") || back.has("error")) {
        history.replaceState(null, "", location.pathname);
        const verifier = tab.get("netloom-verifier");
        tab.del("netloom-verifier");
        showSignIn();
        if (back.has("error")) {
            say(signInOut, errorText({ error: back.get("error") }), false);
        } else if (!verifier) {
            say(signInOut, msg.invalid_ticket, false);
        } else {
            busy([], signInOut, async () => {
                const { ok, data } = await api("POST", "/v1/auth/ticket",
                                               { ticket: back.get("ticket"), verifier, device: deviceName() });
                if (!ok) { say(signInOut, errorText(data), false); return; }
                await signedIn(data);
            });
        }
    } else if (purchase === "done") {
        busy([], accountOut, waitForPro);
    } else {
        if (purchase === "cancelled") { note(msg.purchase_cancelled); }
        busy([], accountOut, load);
    }
})();
`;

function account(lang: Lang, ctx: SiteContext): Content {
    const c = COMMON[lang];
    const t = ACCOUNT_TEXT[lang];
    const social = ctx.google || ctx.github
        ? `<div id="social">`
          + (ctx.google ? `<button type="button" class="alt wide" data-provider="google">${e(c.google)}</button>` : "")
          + (ctx.github ? `<button type="button" class="alt wide" data-provider="github">${e(c.github)}</button>` : "")
          + `<p class="muted or">${e(c.or)}</p></div>`
        : "";

    const body = `<h1>${e(t.title)}</h1>
<p id="purchase" class="note" role="status" hidden></p>
<p id="loading" class="muted">${e(t.loading)}</p>
<div id="signin" class="card" hidden>
<h2 class="first">${e(t.signInTitle)}</h2>
<p>${e(t.intro)}</p>
${social}
<form id="start" novalidate>
<label for="email">${e(c.email)}</label>
<input id="email" type="email" autocomplete="email" inputmode="email" maxlength="254" required>
<button type="submit">${e(c.send)}</button>
</form>
<form id="verify" hidden novalidate>
<label for="code">${e(c.code)}</label>
<input id="code" class="mono code" inputmode="numeric" autocomplete="one-time-code" maxlength="6" pattern="[0-9]{6}" required>
<button type="submit">${e(c.verify)}</button><button type="button" class="link" id="again">${e(c.other)}</button>
</form>
<p id="signin-message" class="message" role="status" aria-live="polite"></p>
</div>
<div id="signed" hidden>
<div class="card">
<h2 class="first">${e(t.yours)}</h2>
<dl class="facts"><dt>${e(t.email)}</dt><dd id="email-out"></dd><dt>${e(t.plan)}</dt><dd id="plan-out"></dd>
<dt>${e(t.since)}</dt><dd id="since-out"></dd></dl>
<p id="plan-note" class="muted"></p>
<p class="muted">${e(t.appHint)}</p>
<div id="buy" hidden><p>${e(t.buyText)}</p><button type="button" id="buy-button">${e(t.buyButton)}</button></div>
<p id="sales-closed" class="muted" hidden>${e(t.salesClosed)}</p>
<div id="orders" hidden><h3>${e(t.orders)}</h3><ul id="order-list"></ul></div>
<p id="student-link"><a href="${href("student", lang)}">${e(t.student)}</a> · <a href="${href("key", lang)}">${e(t.key)}</a></p>
</div>
<div class="card">
<h2 class="first">${e(t.devices)}</h2>
<p class="muted">${e(t.devicesHint)}</p>
<ul id="devices" class="devices"></ul>
</div>
<div class="card">
<h2 class="first">${e(t.session)}</h2>
<button type="button" id="logout" class="alt">${e(t.logout)}</button>
<h3>${e(t.deleteTitle)}</h3>
<p class="muted">${e(t.deleteText)}</p>
<button type="button" id="delete" class="alt">${e(t.deleteButton)}</button>
<div id="confirm" hidden><p class="bad">${e(t.deleteConfirm)}</p>
<button type="button" id="delete-yes" class="danger">${e(t.deleteYes)}</button><button type="button" class="link" id="delete-no">${e(t.cancel)}</button></div>
</div>
<p id="account-message" class="message" role="status" aria-live="polite"></p>
</div>`;

    return {
        title: t.title,
        body,
        script: ACCOUNT_SCRIPT,
        config: { lang, path: LINKS.account[lang], sales: ctx.merchant !== null, msg: { ...c.msg, ...t.msg } },
    };
}

// MARK: - Terms of sale

function terms(lang: Lang, ctx: SiteContext): Content {
    const tr = lang === "tr";
    const seller = ctx.merchant
        ? (tr ? `Bu sitedeki siparişler yetkili satıcımız <strong>${e(ctx.merchant)}</strong> tarafından işlenir.
${e(ctx.merchant)} siparişlerin kayıtlı satıcısıdır (merchant of record): ödemeyi alır, faturayı keser, vergiyi
öder ve ödemeyle ilgili soruları yanıtlar. Satın alırken bu satıcının alıcı koşulları da geçerlidir.`
            : `Our order process is conducted by our online reseller <strong>${e(ctx.merchant)}</strong>.
${e(ctx.merchant)} is the merchant of record for all our orders: it takes the payment, issues the invoice, pays
the tax and handles questions about payments. Its buyer terms also apply when you buy.`)
        : (tr ? `Satışlar henüz açık değil. Açıldığında siparişler, kayıtlı satıcı (merchant of record) olarak
çalışan bir ödeme sağlayıcısı tarafından işlenecek: ödemeyi o alacak, faturayı o kesecek ve vergiyi o ödeyecek.
Sağlayıcının adı satış başlamadan önce burada yazacak.`
            : `Sales are not open yet. When they open, orders will be handled by a payment provider acting as the
merchant of record: it will take the payment, issue the invoice and pay the tax. It will be named here before
sales start.`);

    const body = tr ? `<h1>Satış ve kullanım koşulları</h1>
<p class="muted">${UPDATED.tr}</p>
<h2>1. Biz</h2>
<p>Netloom, ${OPERATOR} tarafından geliştirilir. ${OPERATOR}, Türkiye'de yaşayan bağımsız bir geliştiricinin
çalışma adıdır. Bize ${mail} adresinden ya da ${link("contact", lang, "İletişim")} sayfasındaki yollardan
ulaşabilirsin.</p>
<h2>2. Satıcı</h2>
<p>${seller}</p>
<h2>3. Netloom Pro</h2>
<p>Netloom Pro, Netloom uygulamasında ek özellikleri açan bir lisanstır. Tek seferlik ödemeyle alınır;
abonelik değildir, kendiliğinden yenilenmez ve sonradan ücret alınmaz. Lisans, satın alırken giriş yaptığın
Netloom hesabına (e-posta adresine) bağlanır ve uygulamada bu adresle giriş yaptığın cihazlarda geçerlidir.
Lisans kişiseldir: hesabını başkalarıyla paylaşamaz, lisansı satamaz ya da devredemezsin.</p>
<p>Süresiz (ömür boyu), Netloom ve Netloom Pro sunulduğu sürece demektir; Pro'ya sonradan eklenen özellikler
de lisansına dahildir. Netloom'u sunmayı bırakırsak bunu en az 90 gün önce bu sitede duyururuz.</p>
<h2>4. Fiyat, vergi ve ödeme</h2>
<p>Fiyat ABD doları cinsindendir; geçerli olan, satın aldığın andaki fiyattır. Ülkene göre KDV ya da satış
vergisi ödeme sayfasında eklenebilir. Ödemeyi kayıtlı satıcı alır; kart ya da banka bilgilerini biz hiç
görmeyiz.</p>
<h2>5. Teslim</h2>
<p>Ödeme onaylanınca Pro genellikle birkaç saniye içinde hesabında açılır. Açılmazsa sipariş numaranla bize yaz.</p>
<h2>6. İade ve cayma hakkı</h2>
<p>Satın aldığın günden başlayarak 14 gün içinde sebep sormadan iade ederiz. Ayrıntılar ve yasal cayma hakkın:
${link("refunds", lang, "İade politikası")}.</p>
<h2>7. Ücretsiz sürüm, öğrenci lisansı ve master anahtarlar</h2>
<p>Ücretsiz özellikler ücretsiz kalır. Öğrenci lisansı okul e-posta adresiyle, bir yıllık ve ücretsizdir; okul
adresi olmayan, kötüye kullanılan ya da paylaşılan öğrenci lisanslarını geri alabiliriz. Master anahtarlar
${OPERATOR}'in verdiği kişisel anahtarlardır ve ilk bağlandıkları adrese aittir.</p>
<h2>8. Hesap</h2>
<p>Hesabını istediğin zaman ${link("account", lang, "Hesap")} sayfasından ya da uygulamadan silebilirsin.
Silince hesapla gelen lisanslar, bu siteden alınan Pro da dahil, silinir; sipariş numaranla bize yazarsan
satın aldığın Pro'yu yeni hesabına yeniden tanımlarız. Bu koşulları ağır biçimde çiğneyen hesapları (ör.
lisans paylaşımı, ödeme dolandırıcılığı) kapatabiliriz.</p>
<h2>9. Açık kaynak</h2>
<p>Netloom'un açık kaynak kısmı GPL-3.0-or-later lisansıyla GitHub'da yayımlanır. Bu koşullar, GPL'in o kod
için sana verdiği hakları kısıtlamaz.</p>
<h2>10. Sorumluluk</h2>
<p>Netloom özenle geliştirilir ve test edilir, ama hatasız olduğunu garanti edemeyiz. Ürettiğin dosyaları (ör.
Gerber) üretime göndermeden önce kontrol etmek senin sorumluluğundadır. Yasaların izin verdiği ölçüde Netloom'un
kullanımından doğan dolaylı zararlardan sorumlu değiliz ve sorumluluğumuz Pro için ödediğin tutarla sınırlıdır.
Tüketici olarak sahip olduğun yasal haklar saklıdır.</p>
<h2>11. Değişiklikler</h2>
<p>Koşulları değiştirirsek yeni hali yeni tarihiyle burada yayımlanır. Değişiklikler, daha önce satın aldığın
Pro lisansını geriye dönük olarak daraltmaz.</p>
<h2>12. Uygulanacak hukuk</h2>
<p>Bu koşullara Türkiye Cumhuriyeti hukuku uygulanır. Tüketiciysen yaşadığın ülkenin tüketiciyi koruyan zorunlu
kuralları da geçerlidir. Bir sorun olursa önce bize yaz; çoğu şeyi hızla çözebiliriz.</p>` : `<h1>Terms of sale and use</h1>
<p class="muted">${UPDATED.en}</p>
<h2>1. Who we are</h2>
<p>Netloom is made by ${OPERATOR}, the trading name of an independent developer based in Türkiye. You can reach
us at ${mail} or in the other ways on the ${link("contact", lang, "contact")} page.</p>
<h2>2. The seller</h2>
<p>${seller}</p>
<h2>3. Netloom Pro</h2>
<p>Netloom Pro is a licence that unlocks extra features in the Netloom app. You buy it with a single payment; it
is not a subscription, it does not renew and nothing is charged later. The licence is tied to the Netloom
account (email address) you are signed in with when you buy, and it works on the devices where you sign in to
the app with that address. The licence is personal: you may not share your account, or sell or transfer the
licence.</p>
<p>No end date (lifetime) means for as long as Netloom and Netloom Pro are offered; Pro features added later are
included in your licence. If we ever stop offering Netloom, we will announce it on this website at least 90 days
before.</p>
<h2>4. Price, tax and payment</h2>
<p>Prices are in US dollars; the price at the time you buy applies. VAT or sales tax may be added at checkout,
depending on your country. The merchant of record takes the payment; we never see your card or bank details.</p>
<h2>5. Delivery</h2>
<p>Once the payment is confirmed, Pro usually opens in your account within seconds. If it does not, write to us
with your order number.</p>
<h2>6. Refunds and the right of withdrawal</h2>
<p>We refund any purchase within 14 days of the day you bought it, no questions asked. Details and your legal
right of withdrawal: ${link("refunds", lang, "refund policy")}.</p>
<h2>7. The free version, the student licence and master keys</h2>
<p>The free features stay free. The student licence is free, for a year, with a school email address; we may take
back student licences that do not belong to a school address, are abused or are shared. Master keys are personal
keys given by ${OPERATOR} and belong to the first address they are linked to.</p>
<h2>8. Your account</h2>
<p>You can delete your account at any time on the ${link("account", lang, "account")} page or in the app. Deleting
it deletes the licences that came through it, including Pro bought here; write to us with your order number and
we will put the Pro you bought on your new account. We may close accounts that seriously break these terms (for
example by sharing a licence or by payment fraud).</p>
<h2>9. Open source</h2>
<p>The open-source part of Netloom is published on GitHub under GPL-3.0-or-later. These terms do not limit the
rights the GPL gives you for that code.</p>
<h2>10. Liability</h2>
<p>Netloom is built and tested with care, but we cannot promise it is free of errors. Checking the files you make
(for example Gerber files) before sending them to manufacturing is your responsibility. As far as the law allows,
we are not liable for indirect damage from using Netloom, and our liability is limited to the amount you paid
for Pro. Your statutory rights as a consumer are not affected.</p>
<h2>11. Changes</h2>
<p>If we change these terms, the new version is published here with its date. Changes never narrow a Pro licence
you have already bought.</p>
<h2>12. Governing law</h2>
<p>These terms are governed by the law of the Republic of Türkiye. If you are a consumer, the mandatory consumer
protection rules of the country you live in also apply. If something goes wrong, please write to us first; we can
usually sort it out quickly.</p>`;

    return { title: tr ? "Satış koşulları: Netloom" : "Terms of sale: Netloom", body };
}

// MARK: - Refunds

function refunds(lang: Lang): Content {
    const body = lang === "tr" ? `<h1>İade politikası</h1>
<p class="muted">${UPDATED.tr}</p>
<h2>14 gün, sebep sormadan</h2>
<p>Bu siteden aldığın Netloom Pro'yu, satın aldığın günden başlayarak 14 gün içinde iade edebilirsin. Sebep
sormayız; ödediğin tutarın tamamı, ödediğin yolla geri döner.</p>
<h2>Nasıl</h2>
<p>Ödeme sağlayıcısının sana gönderdiği makbuz e-postasındaki bağlantıyı kullan ya da sipariş numaranla ${mail}
adresine yaz. Sipariş numaran ${link("account", lang, "Hesap")} sayfasında da görünür.</p>
<h2>İadeden sonra</h2>
<p>Pro hesabından kaldırılır. Ücretsiz özellikler ve varsa öğrenci lisansın bundan etkilenmez.</p>
<h2>14 günden sonra</h2>
<p>Pro'nun bir özelliği bizim tarafımızdaki bir hata yüzünden çalışmıyorsa ve hatayı makul bir sürede
düzeltemezsek 14 günden sonra da iade ederiz.</p>
<h2>Yasal cayma hakkı</h2>
<p>AB'de, Birleşik Krallık'ta ve Türkiye'de tüketicilerin uzaktan yapılan satın almalarda 14 günlük cayma hakkı
vardır. Dijital içerikte bu hak, teslimata hemen başlanmasını kabul ettiğinde yasal olarak sona erebilir; biz bu
durumda da 14 gün içindeki iade isteklerini kabul ederiz. Bu politika yasal haklarını hiçbir zaman daraltmaz.</p>
<h2>Ters ibraz</h2>
<p>Bir sorun olursa lütfen önce bize yaz. Ters ibraz (chargeback) ya da ödemenin başka bir yolla geri alınması da
Pro'yu hesabından kaldırır.</p>
<h2>App Store</h2>
<p>Uygulamanın içinden App Store'la yapılan satın almaların iadesini Apple yapar (reportaproblem.apple.com). Bu
politika yalnız bu siteden yapılan satın almalar içindir.</p>` : `<h1>Refund policy</h1>
<p class="muted">${UPDATED.en}</p>
<h2>14 days, no questions asked</h2>
<p>You can get a refund for Netloom Pro bought on this website within 14 days of the day you bought it. We do not
ask why; the whole amount goes back the way you paid.</p>
<h2>How</h2>
<p>Use the link in the receipt email from the payment provider, or write to ${mail} with your order number. Your
order number is also on the ${link("account", lang, "account")} page.</p>
<h2>After the refund</h2>
<p>Pro is removed from your account. The free features and a student licence, if you have one, are not
affected.</p>
<h2>After 14 days</h2>
<p>If a Pro feature does not work because of a fault on our side and we cannot fix it within a reasonable time,
we refund you after 14 days too.</p>
<h2>Your legal right of withdrawal</h2>
<p>Consumers in the EU, the UK and Türkiye have a 14-day right to withdraw from purchases made at a distance. For
digital content this right can legally end once you agree that delivery starts at once; we still accept refund
requests within 14 days in that case. This policy never narrows your statutory rights.</p>
<h2>Chargebacks</h2>
<p>If something goes wrong, please write to us first. A chargeback, or any other reversal of the payment, also
removes Pro from your account.</p>
<h2>App Store</h2>
<p>Purchases made in the app through the App Store are refunded by Apple (reportaproblem.apple.com). This policy
covers only purchases made on this website.</p>`;

    return { title: lang === "tr" ? "İade politikası: Netloom" : "Refund policy: Netloom", body };
}

// MARK: - Privacy (PRIVACY.md)

function privacy(lang: Lang): Content {
    const [english, turkish = ""] = PRIVACY_MD.split(/\n---\n/);
    const source = (lang === "tr" ? turkish : english).replace(/ · Türkçesi aşağıda\./, ".");
    const title = /^# (.+)$/m.exec(source)?.[1] ?? "Privacy";

    return { title, body: markdownToHtml(source) };
}

// MARK: - Contact

function contact(lang: Lang): Content {
    const body = lang === "tr" ? `<h1>İletişim</h1>
<div class="card">
<h2 class="first">E-posta</h2>
<p>${mail}: sorular, destek, iade, hesap ve gizlilik istekleri için.</p>
<p class="muted">Bir siparişle ilgiliyse sipariş numaranı ve satın alırken kullandığın e-posta adresini yaz.
Genellikle birkaç iş günü içinde yanıt veririz.</p>
<h2>Hata bildirimi ve öneriler</h2>
<p>GitHub'da bir kayıt aç: <a href="${ISSUES}">github.com/HiTAF001/Kicad_IPAD/issues</a></p>
<h2>Geliştirici</h2>
<p>Netloom'u ${OPERATOR} (Türkiye) geliştirir.</p>
</div>` : `<h1>Contact</h1>
<div class="card">
<h2 class="first">Email</h2>
<p>${mail}: questions, support, refunds, account and privacy requests.</p>
<p class="muted">If it is about an order, include your order number and the email address you bought with. We
usually answer within a few working days.</p>
<h2>Bugs and ideas</h2>
<p>Open an issue on GitHub: <a href="${ISSUES}">github.com/HiTAF001/Kicad_IPAD/issues</a></p>
<h2>Developer</h2>
<p>Netloom is made by ${OPERATOR} (Türkiye).</p>
</div>`;

    return { title: lang === "tr" ? "İletişim: Netloom" : "Contact: Netloom", body };
}

// MARK: - The dev checkout (DEV_MODE only)

const DEV_SCRIPT = String.raw`
(() => {
    const cfg = JSON.parse(document.getElementById("netloom-config").textContent);
    const out = document.getElementById("message");
    let token = null;
    try { token = localStorage.getItem("netloom-session"); } catch {}
    document.getElementById("pay").addEventListener("click", async () => {
        const response = await fetch("/v1/checkout/dev/pay", { method: "POST",
            headers: { "authorization": "Bearer " + token, "content-type": "application/json" }, body: "{}" });
        if (response.ok) { location.assign(cfg.success); return; }
        out.textContent = "Payment failed: " + response.status;
    });
    document.getElementById("cancel").addEventListener("click", () => location.assign(cfg.cancel));
})();
`;

export function devCheckoutPage(lang: Lang): Response {
    const page = href("account", lang);
    const body = `<div class="card"><h1>Test checkout</h1>
<p>This page stands in for the payment provider on a development server. Paying sends a signed webhook to
/v1/checkout/webhook; no money moves.</p>
<p class="price">${e(PRO_PRICE[lang])}</p>
<button type="button" id="pay">Pay (test)</button><button type="button" class="link" id="cancel">Cancel</button>
<p id="message" class="message bad" role="status"></p></div>`;

    return htmlPage({ lang, title: "Test checkout", alternate: LINKS.account, width: "narrow", body, index: false,
                      script: DEV_SCRIPT, config: { success: `${page}?purchase=done`, cancel: `${page}?purchase=cancelled` } });
}
