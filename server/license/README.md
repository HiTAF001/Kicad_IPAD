# Netloom lisans sunucusu ve web sitesi

Netloom Pro, öğrenci lisansı ve master anahtarlar için küçük bir Cloudflare Worker + D1 veritabanı.
Aynı Worker Netloom'un web sitesini de sunar (aşağıda "Web sitesi ve web satışı"). Uygulama tarafı
`App/License.swift` ve `App/ProViews.swift`.

- **Ücretsiz kullanıcı hesap açmaz.** Hesap yalnız Pro, öğrenci lisansı ya da master anahtar için
  gerekir. Hesap bir e-posta adresidir; şunlardan biriyle kanıtlanır: adrese giden 6 haneli kod
  (şifre yok), **Apple ile giriş**, **Google** ya da **GitHub**. Aynı doğrulanmış adres aynı hesaptır
  (sağlayıcılar adresle birleşir); Apple'ın "E-postamı Gizle" adresi ayrı bir hesap olur.
- **App Store satın alması bu sunucudan geçmez.** StoreKit 2 ile uygulamada açılır; hesap gerekmez.
- **Planlar** (güçlüden zayıfa): `master` (master anahtar: bütün özellikler, sonradan gelecek Pro
  özellikleri de, süresiz), `pro` (web satışı / hediye, yönetici ucu), `student` (öğrenci lisansı,
  bir yıl), `free`. Sunucu Ed25519 ile imzalı bir lisans belirteci (JWT, `EdDSA`) verir; uygulama
  onu Info.plist'teki açık anahtarla **çevrimdışı** doğrular. Belirteç 60 gün geçerli, uygulama
  çevrimiçiyken yeniler. Öğrenci belirteci lisansın bitişinden sonraya taşmaz.
- **Öğrenci lisansı ve master anahtar yalnız web sayfasında alınır** (`/ogrenci` · `/student`,
  `/anahtar` · `/key`). Uygulamadaki giriş bunları vermez ve uygulama bu sayfalara bağlantı
  göstermez (App Review 3.1.1). Kişi sayfada işini bitirir, sonra uygulamaya aynı adresle girer.
- **Öğrenci lisansı:** okul alan adı (`.edu`, `.edu.<ülke>`, `.ac.<ülke>` ve `ACADEMIC_EXTRA`), bir
  yıl, son 30 günde yıllık yenileme, en çok `STUDENT_MAX_YEARS` yıl. Google ya da GitHub hesabının
  doğrulanmış adresi okul adresiyse o da olur.
- **Master anahtar:** `NLM-XXXXX-XXXXX-XXXXX-XXXXX-XXXXX` (25 Crockford base32 karakter, 125 bit).
  Büyük-küçük harf, tire ve boşluk önemsiz; O → 0, I/L → 1 okunur. Sunucuda yalnız normalize
  edilmiş anahtarın SHA-256'sı durur (anahtarın kendisi hiç gelmez). Anahtar ilk bağlandığı
  adrese aittir; cihaz sınırı yok; etiketle iptal edilir. Hesap silinince anahtar serbest kalır
  (App Review hesabınınki hariç).
- **Web sitesi:** tanıtım, fiyat, hesap sayfası (giriş, plan, cihazlar, Pro satın alma, hesabı
  silme), satış koşulları, iade, gizlilik (`PRIVACY.md`'nin kendisi) ve iletişim; Türkçe ve
  İngilizce. Web satışı `CHECKOUT_PROVIDER` boşken kapalıdır: satın al düğmesi görünmez.

## Uç noktalar

| Yöntem ve yol | Ne yapar |
|---|---|
| `GET /v1/health` | çalışıyor mu |
| `GET /v1/keys` | imza anahtarının açık kısmı (`kid`, `x`) |
| `GET /v1/providers` | açık giriş yolları `{email, apple, google, github}` (uygulamanın düğmeleri) |
| `POST /v1/auth/start` `{email, lang}` | giriş kodu gönderir; adres kayıtlı olsun olmasın aynı yanıt |
| `POST /v1/auth/verify` `{email, code, device}` | `{session, license, account}` |
| `POST /v1/auth/apple` `{identity_token, authorization_code?, nonce, device}` | Apple ile giriş → `{session, license, account}` |
| `GET /v1/oauth/{google\|github}/start?challenge=&return=` | sağlayıcıya yönlendirir; `return` = `app`, `ogrenci`, `student`, `anahtar`, `key`, `hesap`, `account` |
| `GET /v1/oauth/{google\|github}/callback` | sağlayıcının dönüşü → `netloom://auth?ticket=` ya da `/<sayfa>#ticket=` |
| `POST /v1/auth/ticket` `{ticket, verifier, device}` | uygulama ya da hesap sayfası Google/GitHub girişini bitirir → `{session, license, account}` |
| `POST /v1/license/refresh` | `Authorization: Bearer <session>` → yeni lisans belirteci |
| `POST /v1/account/logout` | oturumu kapatır |
| `POST /v1/account/delete` | hesabı, oturumları, sağlayıcı bağlarını siler; Apple belirtecini Apple'da iptal eder; master anahtarı serbest bırakır (App Review 5.1.1(v)) |
| `GET /v1/account` | hesap sayfası için: plan, oturumlar (`id`, cihaz, tarihler, `current`), sağlayıcılar, web siparişleri |
| `POST /v1/account/sessions/revoke` `{id}` | hesabın bir cihazını çıkış yaptırır |
| `POST /v1/checkout` `{lang}` | oturumlu hesap için ödeme sağlayıcısının sayfası → `{url}` (satış kapalıyken 404 `sales_closed`) |
| `POST /v1/checkout/webhook` | ödeme sağlayıcısının imzalı bildirimi: ödendi → Pro, iade / ters ibraz → geri alınır |
| `GET /`, `/tr`, `/en`, `/fiyat` · `/pricing`, `/hesap` · `/account`, `/kosullar` · `/terms`, `/iade` · `/refunds`, `/gizlilik` · `/privacy`, `/iletisim` · `/contact` | web sitesi (`/` dili `Accept-Language`'dan seçer); görseller `public/img` |
| `GET /ogrenci`, `GET /student` | öğrenci lisansı sayfası |
| `POST /v1/student/start`, `/verify`, `/ticket` | sayfanın kullandığı uçlar (kod ya da Google/GitHub) |
| `GET /anahtar`, `GET /key` | master anahtar sayfası |
| `POST /v1/master/start` `{key, email}`, `/verify` `{key, email, code}`, `/ticket` `{key, ticket, verifier}` | anahtarı adrese bağlar → `{status: "bound"\|"already", email, plan}` |
| `POST /v1/admin/grant` `{email, plan: "pro"\|"free", source?, reset_student?}` | `ADMIN_TOKEN` ile ömür boyu Pro ver / geri al |
| `GET /v1/admin/account?email=` | hesap durumu, sağlayıcılar, bağlı anahtar etiketleri |
| `GET /v1/admin/master-keys` | anahtar listesi (etiket, bağlı adres, tarihler; özetler gösterilmez) |
| `POST /v1/admin/master-keys` `{keys: [{label, sha256}]}` | anahtar ekler (en çok 30; var olan etiket/özet atlanır) |
| `POST /v1/admin/master-keys/bind` `{label, email\|null}` | anahtarı bir adrese bağlar (`null` serbest bırakır) |
| `POST /v1/admin/master-keys/revoke` `{label, revoked?}` | iptal eder (`"revoked": false` geri alır) |

Hata yanıtları `{"error": "<kod>", ...}`: `invalid_email`, `cooldown` (`retry_after`),
`rate_limited`, `invalid_code` (`attempts_left`), `code_expired`, `too_many_attempts`,
`not_academic`, `student_limit`, `invalid_key`, `key_revoked`, `key_used`, `invalid_ticket`,
`invalid_token`, `email_required`, `provider_disabled`, `provider_failed`, `unauthorized`,
`mail_failed`, `mail_unavailable`, `server_not_configured`, `not_found`, `sales_closed`,
`already_pro`, `checkout_failed`, `bad_signature`. Google/GitHub dönüşünde hata
`error=` olarak gelir: `cancelled`, `email_unverified`, `provider_failed`, `provider_disabled`,
`rate_limited`.

## Güvenlik

- Kodlar `crypto.getRandomValues` ile (modulo sapması yok), 10 dakika geçerli, 5 deneme, yeniden
  gönderme 60 sn sonra. Deneme hakkı karşılaştırmadan önce atomik olarak düşülür; doğru kod bir
  kez kullanılır. Master anahtar kodu, istendiği anahtara bağlıdır.
- **Google/GitHub:** istemci (uygulama ya da sayfa) rastgele bir doğrulayıcı tutar, sunucuya yalnız
  SHA-256'sını yollar (PKCE gibi). Sağlayıcıdan dönen kod sunucuda takas edilir (istemci sırrı
  Worker sırrıdır), sonuç 5 dakikalık tek kullanımlık bir bilete döner; bilet yalnız doğrulayıcıyla
  ve yalnız istendiği yerde (uygulama / öğrenci / anahtar sayfası) çalışır. Yanlış doğrulayıcı bileti
  yakar. Google kimlik belirteci Google'ın JWKS'iyle (RS256) doğrulanır; GitHub'da birincil ve
  doğrulanmış adres alınır, erişim belirteci saklanmaz.
- **Apple:** kimlik belirteci Apple'ın JWKS'iyle (aud = paket kimliği) ve uygulamanın nonce'uyla
  doğrulanır. Yetki kodu yenileme belirtecine çevrilir, `OTP_PEPPER`'dan türeyen anahtarla AES-GCM
  şifreli saklanır ve yalnız hesap silinirken Apple'da iptal için kullanılır.
- Hız sınırları: IP başına saatte 20 kod isteği, 60 doğrulama ve 30 Google/GitHub başlangıcı; adres
  başına saatte 6 kod.
- Saklananlar: doğrulanmış hesapların e-posta adresi, planı ve öğrenci tarihleri; sağlayıcı bağları
  (sağlayıcı, kullanıcı kimliği, adres); master anahtarların özeti, etiketi ve bağlı adresi;
  oturumların yalnız SHA-256'sı ve cihaz türü ("iPad"). Kodlar, bekleyen girişler, biletler ve
  IP'ler yalnız `OTP_PEPPER` ile tuzlanmış özet olarak durur ve günlük temizlikte silinir (cron
  `17 3 * * *`). Bir yıldan uzun kullanılmayan oturumlar da silinir.
- Gövde yalnız `application/json` ve en çok 4 KB: başka bir sitenin formu istek gönderemez, çerez
  yok. Sayfalar nonce'lu CSP ile gelir (başka siteden betik, stil, görsel yüklenmez), çerçeveye
  alınamaz; formlu sayfalar (hesap, öğrenci, anahtar) arama motorlarına kapalıdır.
- Hesap sayfasının oturumu tarayıcının `localStorage`'ında durur (çerez değil); bütün metin
  `textContent` ile yazılır. Her oturumun herkese açık olmayan bir `id`'si vardır (24 hex); bir
  cihazı çıkış yaptırmak yalnız aynı hesabın oturumları için çalışır.

## Yerelde geliştirme ve test

Node 24 yeter (TypeScript'i doğrudan çalıştırır); global kurulum gerekmez.

```powershell
cd server\license
npm ci
npm test              # node:test; bellekte D1 (node:sqlite), sahte saat, e-posta, SMTP ve sağlayıcılar
npm run typecheck
```

Testler vitest yerine Node'un kendi test aracını kullanır: ek paket indirmeden çalışır ve D1 de
SQLite olduğu için aynı SQL (`?1` parametreleri, `ON CONFLICT`, `RETURNING`) aynen sınanır. Google,
GitHub ve Apple test RSA anahtarıyla imzalayan sahte bir `fetch` ile, SMTP senaryolu bir sunucuyla
oynanır. Gerçek Workers çalışma zamanında denemek için:

```powershell
Copy-Item .dev.vars.example .dev.vars
# yalnız yerel deneme için atılacak bir anahtar; çıkan satırı .dev.vars'ta LICENSE_SIGNING_KEY'e yaz,
# OTP_PEPPER ve ADMIN_TOKEN'a da rastgele bir şey yaz
node -e "crypto.subtle.generateKey({name:'Ed25519'},true,['sign']).then(async k=>console.log(Buffer.from(await crypto.subtle.exportKey('pkcs8',k.privateKey)).toString('base64')))"
npm run db:migrate:local
npm run dev                              # http://localhost:8788, kodlar konsola yazılır
```

`.dev.vars` git'e girmez. Üretim anahtarı (`npm run keygen`) yerel denemede kullanılmaz.
Web satışını yerelde baştan sona denemek için `.dev.vars`'a `CHECKOUT_PROVIDER=dev` ve
`CHECKOUT_WEBHOOK_SECRET=<rastgele 16+ karakter>` ekle: hesap sayfasındaki "Pro'yu satın al" bir test
ödeme sayfası açar, "Pay (test)" imzalı bir webhook gönderir ve Pro açılır. `dev` yalnız
`DEV_MODE=1` ile çalışır.

## Web sitesi ve web satışı

- Sayfalar `src/site.ts` (tanıtım, fiyat, hesap, koşullar, iade, iletişim), ortak çerçeve
  `src/layout.ts` (menü, alt bağlantılar, açık/koyu renk, güvenlik başlıkları); öğrenci ve anahtar
  sayfaları da aynı çerçevededir. Görseller `public/img` (Workers statik dosyaları, `[assets]`).
- **Gizlilik sayfası `PRIVACY.md`'dir.** `PRIVACY.md`'yi değiştirince `npm run sync-privacy` çalıştır
  (`src/privacy-text.ts`'i yeniden yazar); kopya eskiyse `npm test` başarısız olur.
- **Satış kapalı** (`CHECKOUT_PROVIDER = ""`): fiyat sayfası "satış ilk Pro özelliğiyle açılacak"
  der, hesap sayfasında satın al düğmesi yoktur, `/v1/checkout` ve webhook 404 döner. Hesap açmak,
  öğrenci lisansı ve master anahtar satıştan bağımsız çalışır.
- **Ödeme sağlayıcısı seçilince** yalnız `src/checkout.ts`'e bir bağdaştırıcı yazılır
  (`CheckoutProvider`): `createCheckout` sağlayıcıda hesaba özel bir ödeme sayfası açar (hesap
  kimliği `custom_data` / `metadata` olarak gider), `readWebhook` imzayı denetler ve olayları
  `paid` / `refunded`'a çevirir (Paddle: `transaction.completed`, onaylanmış iade/ters ibraz
  düzeltmeleri; Polar: `order.paid`, `order.refunded`; yalnız Pro ürününün siparişleri). Sonra
  `wrangler.toml`'da `CHECKOUT_PROVIDER`, sır olarak `CHECKOUT_WEBHOOK_SECRET` (ve sağlayıcının API
  anahtarı), sağlayıcıda webhook adresi `https://netloom-license.seyhanlabs.workers.dev/v1/checkout/webhook`.
  Satış koşullarındaki satıcı adı bağdaştırıcının `merchant` alanından gelir.
- **Sipariş işleme** (`fulfil`) tekrar eden ve sırası karışan bildirimlere dayanıklıdır: bir sipariş
  bir kez Pro verir (`pro_source = "web"`), önce gelen iade sonraki ödemeyi etkisiz kılar, iade
  Pro'yu yalnız Pro web'den geldiyse ve başka ödenmiş sipariş kalmadıysa geri alır (hediye Pro
  kalır). Hesap kimliği yoksa alıcının adresiyle hesap bulunur ya da açılır. `orders` tablosu
  yalnız sipariş numarası, durum, hesap ve tarihleri tutar; hesap silinince sipariş hesapsız kalır.
- **Fatih'in onaylaması gereken taahhütler** (koşullar ve iade sayfasında): 14 gün sebepsiz iade,
  sonradan gelen Pro özellikleri lisansa dahil, Netloom kapanırsa 90 gün önceden duyuru, Türkiye
  hukuku. Satıcı adı "Fatih Yenigün (Türkiye'de bağımsız geliştirici)"; sağlayıcı yasal ad ya da adres
  isterse `layout.ts` → `OPERATOR` ve iletişim sayfası güncellenir.

## Kurulum ve yayın (Fatih yapar)

Her adım dışa dönük; anahtarları ve şifreleri sohbete yapıştırma. `wrangler secret put` değeri
sorar ya da borudan okur, ekrana yazmaz. Adres `https://netloom-license.seyhanlabs.workers.dev`
(sonra kendi alan adına taşınırsa `PUBLIC_URL`'u ve sağlayıcıların dönüş adreslerini değiştir).

1. **E-posta (ücretsiz, alan adı gerekmez): ayrı bir Gmail hesabı.**
   - Kodları göndermek için yeni bir Gmail hesabı aç (kişisel hesabını kullanma).
   - Hesapta 2 Adımlı Doğrulama'yı aç, sonra Google Hesabı → Güvenlik → **Uygulama şifreleri** →
     "Netloom" adıyla bir şifre oluştur (16 harf).
   - `wrangler.toml`: `EMAIL_PROVIDER = "smtp"`, `SMTP_USER = "<o Gmail adresi>"`,
     `MAIL_FROM = "Netloom <aynı Gmail adresi>"` (Gmail yalnız kendi adresinden gönderir).
   - `npx wrangler secret put SMTP_PASSWORD` → uygulama şifresini oraya yaz (sohbete değil).
   - Gmail günde birkaç yüz e-posta gönderir (yaklaşık 500); büyüyünce alan adı + Resend ya da
     Cloudflare Email Service'e geçilir (`EMAIL_PROVIDER = "resend"` / `"cloudflare"`, ikisi de
     doğrulanmış bir alan adı ister). Worker yalnız 25. portu kapatır; Gmail 465'ten (TLS) gider.
2. **Veritabanı:** `npx wrangler d1 create netloom_license` → çıkan `database_id`'yi
   `wrangler.toml`'a yaz, sonra `npm run db:migrate`.
3. **İmza anahtarı:** `npm run keygen`, sonra
   `Get-Content signing-key.pkcs8.b64 | npx wrangler secret put LICENSE_SIGNING_KEY`.
   `signing-key.pkcs8.b64`'ü güvenli bir yere yedekle (parola yöneticisi). Yazdırılan açık anahtar
   `project.yml` → `NetloomLicensePublicKeys`'e girer.
4. **Diğer sırlar** (rastgele değer üretip doğrudan yükler, ekranda görünmez):

   ```powershell
   node -e "process.stdout.write(require('crypto').randomBytes(32).toString('base64url'))" | npx wrangler secret put OTP_PEPPER
   node -e "process.stdout.write(require('crypto').randomBytes(32).toString('base64url'))" | npx wrangler secret put ADMIN_TOKEN
   ```

   `ADMIN_TOKEN`'ı kendin kullanacaksan önce bir değişkene al ve parola yöneticisine kaydet.
   App Review için: `wrangler.toml`'da `REVIEW_EMAIL`, sır olarak `REVIEW_CODE` (6 rakam).
   **`OTP_PEPPER` bir daha değişmemeli:** bütün özetler ve şifreli Apple belirteçleri ona bağlı.
5. **Master anahtarlar:** anahtarlar senin bilgisayarında kalır; sunucuya yalnız özetleri gider.
   Özet dosyasından SQL üret, çalıştır, sonra SQL dosyasını sil (git `*.seed.sql`'i yok sayar):

   ```powershell
   node scripts\seed-master-keys.mjs <özet dosyası.json> --bind <inceleme anahtarının etiketi>=<REVIEW_EMAIL>
   npx wrangler d1 execute netloom_license --remote --file master-keys.seed.sql
   Remove-Item master-keys.seed.sql
   ```

   Özet dosyası: `{"keys": [{"label": "...", "sha256": "<64 hex>"}, ...]}`. `--bind` inceleme
   anahtarını App Review adresine önceden bağlar; Apple'a anahtar değil, `REVIEW_EMAIL` + `REVIEW_CODE`
   verilir. Arkadaşlar anahtarlarını `/anahtar` sayfasında kendi adreslerine bağlar.
6. **Google ile giriş** (isteğe bağlı): console.cloud.google.com → yeni proje "Netloom" →
   APIs & Services → OAuth consent screen (External; uygulama adı Netloom; kapsamlar yalnız
   `openid` ve `email`; sonra **Publish app**, yoksa yalnız test kullanıcıları girebilir) →
   Credentials → Create credentials → OAuth client ID → **Web application** → Authorized redirect
   URIs: `https://netloom-license.seyhanlabs.workers.dev/v1/oauth/google/callback`.
   `wrangler.toml`: `GOOGLE_CLIENT_ID = "<client id>"`; `npx wrangler secret put GOOGLE_CLIENT_SECRET`.
7. **GitHub ile giriş** (isteğe bağlı): github.com → Settings → Developer settings → OAuth Apps →
   New OAuth App → Homepage `https://netloom-license.seyhanlabs.workers.dev/key`, Authorization
   callback URL `https://netloom-license.seyhanlabs.workers.dev/v1/oauth/github/callback` →
   Client ID'yi `wrangler.toml`'da `GITHUB_CLIENT_ID`'ye yaz, "Generate a new client secret" →
   `npx wrangler secret put GITHUB_CLIENT_SECRET`.
8. **Apple ile giriş** (ücretli Apple Developer Program gerekir; o zamana kadar kapalı):
   developer.apple.com → Identifiers → `io.github.hitaf001.netloom` → Sign in with Apple'ı aç; Keys →
   **+** → Sign in with Apple → .p8 dosyasını indir. `wrangler.toml`: `APPLE_CLIENT_ID =
   "io.github.hitaf001.netloom"`, `APPLE_TEAM_ID`, `APPLE_KEY_ID`;
   `Get-Content AuthKey_<KEYID>.p8 -Raw | npx wrangler secret put APPLE_PRIVATE_KEY`.
   Uygulamada: Sign in with Apple yeteneği (entitlement) + `project.yml` → `NetloomSignInWithApple:
   true`. **Google ve GitHub düğmeleri uygulamada yalnız Apple ile giriş açıkken görünür** (App
   Review 4.8); web sayfalarında hep görünürler.
9. **Yayın:** önce yeni göçler (`npm run db:migrate`, ör. `0003_web_site.sql`), sonra `npm run deploy`
   (wrangler bu klasörde yerel kurulu; `npx wrangler login` bir kez).
10. **Uygulama:** `project.yml` → `NetloomLicenseServer: "https://netloom-license.seyhanlabs.workers.dev"`.
    Pro ekranı (`NetloomProEnabled`) gerçek bir Pro özelliği olana kadar kapalı kalır.

## Yönetim

```powershell
$env:NETLOOM_ADMIN_TOKEN = "<parola yöneticisindeki ADMIN_TOKEN>"
$h = @{ Authorization = "Bearer $env:NETLOOM_ADMIN_TOKEN" }
$api = "https://netloom-license.seyhanlabs.workers.dev"
```

Web satışı ya da hediye için ömür boyu Pro (adresin hesabı yoksa açılır; kişi sonra uygulamada
aynı adresle girer):

```powershell
Invoke-RestMethod -Method Post -Uri "$api/v1/admin/grant" -Headers $h `
    -ContentType application/json -Body '{"email":"ad@example.com","plan":"pro","source":"web"}'
Invoke-RestMethod -Uri "$api/v1/admin/account?email=ad@example.com" -Headers $h
```

`"plan":"free"` Pro'yu geri alır; `"reset_student": true` öğrenci yıllarını sıfırlar. Web satışları
ödeme sağlayıcısının webhook'uyla kendiliğinden işlenir (yukarıda "Web sitesi ve web satışı").

Master anahtarlar:

```powershell
Invoke-RestMethod -Uri "$api/v1/admin/master-keys" -Headers $h            # kim neye bağlı
Invoke-RestMethod -Method Post -Uri "$api/v1/admin/master-keys/revoke" -Headers $h `
    -ContentType application/json -Body '{"label":"<etiket>"}'             # iptal ("revoked": false geri alır)
Invoke-RestMethod -Method Post -Uri "$api/v1/admin/master-keys/bind" -Headers $h `
    -ContentType application/json -Body '{"label":"<etiket>","email":null}' # serbest bırak
```

**App Review bitince** inceleme anahtarını iptal et (yukarıdaki `revoke`).

**Anahtar değişimi:** yeni anahtarı `keygen --force` ile üret ve yükle; eski açık anahtarı
`NetloomLicensePublicKeys`'te yenisinin yanında tut. Eski belirteçler en geç 60 gün içinde
yenilenir; sonra eski anahtarı listeden çıkar.
