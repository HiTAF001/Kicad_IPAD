# Netloom lisans sunucusu

Netloom Pro ve öğrenci lisansı için küçük bir Cloudflare Worker + D1 veritabanı. Uygulama
tarafı `App/License.swift` ve `App/ProViews.swift`.

- **Ücretsiz kullanıcı hesap açmaz.** Hesap yalnız Pro ya da öğrenci lisansı için gerekir: e-posta
  adresine giden 6 haneli kodla giriş (şifre yok).
- **App Store satın alması bu sunucudan geçmez.** StoreKit 2 ile uygulamada açılır; hesap gerekmez.
- **Sunucu lisansı:** web satışı / hediye (yönetici ucu) ya da öğrenci lisansı. Sunucu Ed25519 ile
  imzalı bir lisans belirteci (JWT, `EdDSA`) verir; uygulama onu Info.plist'teki açık anahtarla
  **çevrimdışı** doğrular. Belirteç 60 gün geçerli, uygulama çevrimiçiyken yeniler. Öğrenci
  belirteci lisansın bitişinden sonraya taşmaz.
- **Öğrenci lisansı yalnız web sayfasında verilir** (`/ogrenci`, İngilizcesi `/student`): okul
  alan adı (`.edu`, `.edu.<ülke>`, `.ac.<ülke>` ve `ACADEMIC_EXTRA`), bir yıl, son 30 günde yıllık
  yenileme, en çok `STUDENT_MAX_YEARS` yıl. Uygulamadaki giriş öğrenci lisansı vermez ve uygulama bu
  sayfaya bağlantı göstermez (App Review 3.1.1).

## Uç noktalar

| Yöntem ve yol | Ne yapar |
|---|---|
| `GET /v1/health` | çalışıyor mu |
| `GET /v1/keys` | imza anahtarının açık kısmı (`kid`, `x`) |
| `POST /v1/auth/start` `{email, lang}` | giriş kodu gönderir; adres kayıtlı olsun olmasın aynı yanıt |
| `POST /v1/auth/verify` `{email, code, device}` | `{session, license, account}` |
| `POST /v1/license/refresh` | `Authorization: Bearer <session>` → yeni lisans belirteci |
| `POST /v1/account/logout` | oturumu kapatır |
| `POST /v1/account/delete` | hesabı, oturumları ve bekleyen kodları siler (App Review 5.1.1(v)) |
| `GET /ogrenci`, `GET /student` | öğrenci lisansı sayfası |
| `POST /v1/student/start`, `/v1/student/verify` | sayfanın kullandığı uçlar |
| `POST /v1/admin/grant` `{email, plan: "pro"\|"free", source?, reset_student?}` | `ADMIN_TOKEN` ile ömür boyu Pro ver / geri al |
| `GET /v1/admin/account?email=` | `ADMIN_TOKEN` ile hesap durumu |

Hata yanıtları `{"error": "<kod>", ...}`: `invalid_email`, `cooldown` (`retry_after`),
`rate_limited`, `invalid_code` (`attempts_left`), `code_expired`, `too_many_attempts`,
`not_academic`, `student_limit`, `unauthorized`, `mail_failed`, `mail_unavailable`,
`server_not_configured`.

## Güvenlik

- Kodlar `crypto.getRandomValues` ile (modulo sapması yok), 10 dakika geçerli, 5 deneme, yeniden
  gönderme 60 sn sonra. Deneme hakkı karşılaştırmadan önce atomik olarak düşülür; doğru kod bir
  kez kullanılır.
- Hız sınırları: IP başına saatte 20 kod isteği ve 60 doğrulama, adres başına saatte 6 kod.
- Saklananlar: doğrulanmış hesapların e-posta adresi, planı ve öğrenci tarihleri; oturumların
  yalnız SHA-256'sı ve cihaz türü ("iPad"). Kodlar, bekleyen adresler ve IP'ler yalnız
  `OTP_PEPPER` ile tuzlanmış özet olarak durur ve günlük temizlikte silinir (cron `17 3 * * *`).
  Bir yıldan uzun kullanılmayan oturumlar da silinir.
- Gövde yalnız `application/json` ve en çok 4 KB: başka bir sitenin formu istek gönderemez, çerez
  yok. Öğrenci sayfası nonce'lu CSP ile gelir, çerçeveye alınamaz.

## Yerelde geliştirme ve test

Node 24 yeter (TypeScript'i doğrudan çalıştırır); global kurulum gerekmez.

```powershell
cd server\license
npm ci
npm test              # node:test, bellekte D1 (node:sqlite), sahte saat ve e-posta
npm run typecheck
```

Testler vitest yerine Node'un kendi test aracını kullanır: ek paket indirmeden çalışır ve D1 de
SQLite olduğu için aynı SQL (`?1` parametreleri, `ON CONFLICT`, `RETURNING`) aynen sınanır. Gerçek
Workers çalışma zamanında denemek için:

```powershell
Copy-Item .dev.vars.example .dev.vars
# yalnız yerel deneme için atılacak bir anahtar; çıkan satırı .dev.vars'ta LICENSE_SIGNING_KEY'e yaz,
# OTP_PEPPER ve ADMIN_TOKEN'a da rastgele bir şey yaz
node -e "crypto.subtle.generateKey({name:'Ed25519'},true,['sign']).then(async k=>console.log(Buffer.from(await crypto.subtle.exportKey('pkcs8',k.privateKey)).toString('base64')))"
npm run db:migrate:local
npm run dev                              # http://localhost:8788, kodlar konsola yazılır
```

`.dev.vars` git'e girmez. Üretim anahtarı (`npm run keygen`) yerel denemede kullanılmaz.

## Kurulum ve yayın (Fatih yapar)

Her adım dışa dönük; anahtarları sohbete yapıştırma. `wrangler secret put` değeri sorar ya da
borudan okur, ekrana yazmaz.

1. **Alan adı.** E-posta göndermek için senin olan bir alan adı gerekir (ör. `netloom.app`).
   Cloudflare'e ekle (Websites → Add a site). Sunucu da `license.<alan adı>` altında durursa
   `workers.dev` adreslerini engelleyen ağlardan da çalışır.
2. **E-posta sağlayıcı** (birini seç):
   - **Resend** (ücretsiz katman ayda 3.000 e-posta): resend.com → Domains → alan adını ekle,
     verdiği DNS kayıtlarını Cloudflare'e gir, API anahtarı oluştur. Sonra
     `npx wrangler secret put RESEND_API_KEY`. `wrangler.toml`: `EMAIL_PROVIDER = "resend"`.
   - **Cloudflare Email Service**: `npx wrangler email sending enable <alan adı>`; herhangi bir
     adrese göndermek Workers Paid (aylık 5 USD) ister. `wrangler.toml`'da `[[send_email]]`
     bloğunu aç, `EMAIL_PROVIDER = "cloudflare"`.
   - Her iki durumda `MAIL_FROM = "Netloom <kod@<alan adı>>"`.
3. **Veritabanı:** `npx wrangler d1 create netloom_license` → çıkan `database_id`'yi
   `wrangler.toml`'a yaz, sonra `npm run db:migrate`.
4. **İmza anahtarı:** `npm run keygen`, sonra
   `Get-Content signing-key.pkcs8.b64 | npx wrangler secret put LICENSE_SIGNING_KEY`.
   `signing-key.pkcs8.b64`'ü güvenli bir yere yedekle (parola yöneticisi). Yazdırılan açık anahtar
   `project.yml` → `NetloomLicensePublicKeys`'e girer.
5. **Diğer sırlar** (rastgele değer üretip doğrudan yükler, ekranda görünmez):

   ```powershell
   node -e "process.stdout.write(require('crypto').randomBytes(32).toString('base64url'))" | npx wrangler secret put OTP_PEPPER
   node -e "process.stdout.write(require('crypto').randomBytes(32).toString('base64url'))" | npx wrangler secret put ADMIN_TOKEN
   ```

   `ADMIN_TOKEN`'ı kendin kullanacaksan önce bir değişkene al ve parola yöneticisine kaydet.
   App Review için: `wrangler.toml`'da `REVIEW_EMAIL`, sır olarak `REVIEW_CODE` (6 rakam).
   `OTP_PEPPER` sonradan değişirse bekleyen kodlar ve hız sınırı sayaçları geçersiz olur
   (hesaplar ve oturumlar etkilenmez).
6. **Yayın:** `npm run deploy` (wrangler bu klasörde yerel kurulu; `npx wrangler login` bir kez).
   Adres `https://netloom-license.seyhanlabs.workers.dev` olur. İstersen Workers → netloom-license
   → Settings → Domains & Routes → Custom domain: `license.<alan adı>`.
7. **Uygulama:** `project.yml` → `NetloomLicenseServer: "https://license.<alan adı>"`. Pro ekranı
   (`NetloomProEnabled`) gerçek bir Pro özelliği olana kadar kapalı kalır.

## Yönetim

Web satışı ya da hediye için ömür boyu Pro (adresin hesabı yoksa açılır; kişi sonra uygulamada
aynı adresle girer):

```powershell
$env:NETLOOM_ADMIN_TOKEN = "<parola yöneticisindeki ADMIN_TOKEN>"
$h = @{ Authorization = "Bearer $env:NETLOOM_ADMIN_TOKEN" }
Invoke-RestMethod -Method Post -Uri https://license.<alan adı>/v1/admin/grant -Headers $h `
    -ContentType application/json -Body '{"email":"ad@example.com","plan":"pro","source":"web"}'
Invoke-RestMethod -Uri "https://license.<alan adı>/v1/admin/account?email=ad@example.com" -Headers $h
```

`"plan":"free"` Pro'yu geri alır; `"reset_student": true` öğrenci yıllarını sıfırlar. Bir ödeme
sağlayıcı (LemonSqueezy / Paddle) gelince onun webhook'u aynı işi yapacak bir uca bağlanır.

**Anahtar değişimi:** yeni anahtarı `keygen --force` ile üret ve yükle; eski açık anahtarı
`NetloomLicensePublicKeys`'te yenisinin yanında tut. Eski belirteçler en geç 60 gün içinde
yenilenir; sonra eski anahtarı listeden çıkar.
