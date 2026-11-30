# Netloom privacy policy

*Last updated: 29 November 2026 · Türkçesi aşağıda.*

Netloom (by Seyhan Labs) is an app for viewing and editing PCB and schematic files on iPad and
iPhone.

- **No data collection.** Netloom does not collect, store or share personal data. It has no
  accounts, no analytics, no advertising and no tracking.
- **No network access.** The app does not connect to the internet. The files you open stay on
  your device or in the storage provider you pick (for example iCloud Drive or OneDrive), which
  the app reaches only through the iPadOS / iOS file picker.
- **Settings on the device.** A few preferences (grid step, finger drawing, the footprint folder
  you chose) are kept in the app's own settings on your device and are removed when you delete the
  app.
- **Linked folders and recent projects.** Folders you link under "Projects and locations" and the
  projects you opened recently are kept as links (bookmarks) in the same on-device settings, so the
  app can open them again. Your files stay in the storage you picked; Netloom reads and saves them
  there and does not copy or upload them anywhere. Removing a link does not touch the files.
- **Crash reports.** If you have agreed to share analytics with Apple, Apple may send crash reports
  to the developer under Apple's own privacy policy. They contain no file contents.
- **Children.** The app does not collect data from anyone, including children.

## Netloom Pro and the optional account (not available yet)

The statements above describe the app as it is today. When Netloom Pro becomes available, this
section applies: the app then talks to the App Store and to our licence server. Nothing else
changes.

- **Buying Pro in the app needs no account.** The one-time in-app purchase goes through Apple's
  App Store; Seyhan Labs receives no payment details and the purchase is not sent to our server.
  Buying Pro on the website is described in the next section.
- **Without an account** the app asks our licence server only which ways of signing in are
  available. That request carries no personal data or identifier, and the server does not store
  it.
- **Signing in is optional.** It is only for using a licence you got outside the App Store (for
  example Pro bought on the website, a gift, the free student licence or a key from Seyhan Labs)
  on your iPad. You sign in
  with a 6-digit code sent to your email address (there is no password), or, if you choose, with
  Sign in with Apple, Google or GitHub.
- **Signing in with Apple, Google or GitHub.** We receive only your verified email address and
  that service's user ID for you, which ties the sign-in to your Netloom account; accounts with the
  same verified email address are the same account. From GitHub we read your primary verified
  email address once; its access token is not stored. With Sign in with Apple you can hide your
  address (Apple then gives us a relay address). Apple also gives us a token that we store
  encrypted and use only to end the Sign in with Apple link with Apple when you delete your
  account. These services handle the sign-in under their own privacy policies.
- **What is stored, and why.** For a signed-in account our licence server keeps your email
  address, your plan (Pro, student, key or free) with its dates, the services you signed in with
  (as above), and for each signed-in device a session (stored only as a hash) with the device type
  ("iPad"). A key you redeemed is stored only as a hash, with the email address it belongs to. This
  is used only to deliver your licence, never for marketing, analytics or tracking, and never sold
  or shared.
- **Short-lived data.** Sign-in codes and the one-time data of a sign-in in progress are stored
  only as hashes and expire within 10 minutes. To stop abuse, the server counts requests per IP
  address and per email address; it keeps these only as salted hashes and deletes them within a
  day.
- **Service providers.** The licence server runs on Cloudflare (Workers and D1). Code emails are
  sent from a Seyhan Labs Gmail address through Google's mail service. Apple, Google or GitHub take
  part only when you sign in with them, and the payment provider only when you buy on the website.
- **Deleting your data.** In the app open Netloom Pro → Delete account, or use Delete account on
  the website's account page: your email address,
  sessions, sign-in links and any licence that came through the account are deleted from the
  server at once, and a Sign in with Apple link is ended with Apple. A key you redeemed is
  released. Signing out removes the session from your device and the server. App Store purchases
  are not affected.
- **The student licence and keys** are redeemed on the Netloom website, with a code sent to your
  email address or by signing in with Google or GitHub. For the student licence the address is
  checked only by its domain. Both are stored as described above.

## The Netloom website

This applies to the Netloom website (https://netloom-license.seyhanlabs.workers.dev), where you can
open an account, get the student licence, link a key and, once sales open, buy Pro.

- **No cookies, analytics or ads.** The website sets no cookies and loads no analytics, advertising
  or other third-party scripts. Cloudflare, which hosts it, handles your IP address to deliver the
  pages and to protect them from attacks, under its own privacy policy. Seyhan Labs keeps no logs
  of your visits.
- **Your account on the website** is the same account as in the app, with the same ways of signing
  in and the same stored data as described above. Your browser keeps the session in its local
  storage (not in a cookie) until you sign out. Each session is stored with a short label of your
  browser and system (for example "Web · Chrome, Windows") so that the account page can list your
  signed-in devices and sign them out.
- **Buying Pro on the website.** The payment is handled by our payment provider, which is the
  merchant of record: it is the seller of the order, takes the payment and your billing details
  under its own privacy policy, issues the invoice and pays the tax. Seyhan Labs never sees your
  card or bank details. From the provider we receive the order number, its status (paid or
  refunded) and the email address you bought with. We store the order number and its status with
  your account to unlock Pro and to handle refunds. The provider is named in the terms of sale on
  the website.
- **Deleting.** Deleting your account (on the website or in the app) deletes it as described above,
  including Pro bought on the website. The payment provider keeps its order records as tax law
  requires; we keep only the order number and its status, no longer linked to an account, so that
  a later refund or support request can be matched.

Questions: write to seyhanlabs@gmail.com or open an issue at
https://github.com/HiTAF001/Kicad_IPAD/issues.

If this policy changes, the new version is published here with a new date.

---

# Netloom gizlilik politikası

*Son güncelleme: 29 Kasım 2026.*

Netloom (Seyhan Labs), iPad ve iPhone'da PCB ve şema dosyalarını görüntüleme ve düzenleme
uygulamasıdır.

- **Veri toplanmaz.** Netloom kişisel veri toplamaz, saklamaz ve paylaşmaz. Hesap, analiz, reklam
  ve takip yoktur.
- **İnternet bağlantısı yoktur.** Uygulama internete bağlanmaz. Açtığın dosyalar cihazında ya da
  seçtiğin depolama hizmetinde (ör. iCloud Drive, OneDrive) kalır; uygulama onlara yalnız iPadOS /
  iOS dosya seçicisiyle erişir.
- **Ayarlar cihazda.** Birkaç tercih (ızgara adımı, parmakla çizim, seçtiğin footprint klasörü)
  cihazındaki uygulama ayarlarında tutulur ve uygulamayı silince silinir.
- **Bağlı klasörler ve son projeler.** "Projeler ve konumlar"da bağladığın klasörler ve son açtığın
  projeler, uygulama onları yeniden açabilsin diye aynı cihaz ayarlarında bağlantı (yer imi) olarak
  tutulur. Dosyaların seçtiğin depolamada kalır; Netloom onları orada okur ve kaydeder, hiçbir yere
  kopyalamaz ya da yüklemez. Bir bağlantıyı kaldırmak dosyalara dokunmaz.
- **Çökme raporları.** Apple ile analiz paylaşmayı kabul ettiysen Apple, kendi gizlilik politikası
  altında çökme raporlarını geliştiriciye iletebilir. Bu raporlarda dosya içeriği yoktur.
- **Çocuklar.** Uygulama, çocuklar dahil kimseden veri toplamaz.

## Netloom Pro ve isteğe bağlı hesap (henüz yok)

Yukarıdakiler uygulamanın bugünkü halini anlatır. Netloom Pro çıktığında bu bölüm geçerli olur:
uygulama o zaman App Store'la ve lisans sunucumuzla konuşur. Başka bir şey değişmez.

- **Pro'yu uygulamada satın almak hesap gerektirmez.** Uygulama içi tek seferlik satın alma Apple'ın
  App Store'u üzerinden yapılır; Seyhan Labs ödeme bilgisi almaz, satın alma sunucumuza gönderilmez.
  Pro'yu web sitesinden satın almak bir sonraki bölümde anlatılıyor.
- **Hesap yokken** uygulama lisans sunucumuza yalnız hangi giriş yollarının açık olduğunu sorar. Bu
  istekte kişisel veri ya da kimlik yoktur ve sunucu onu saklamaz.
- **Giriş yapmak isteğe bağlıdır.** Yalnız App Store dışından aldığın bir lisansı (ör. web
  sitesinden alınan Pro, hediye, ücretsiz öğrenci lisansı ya da Seyhan Labs'in verdiği bir anahtar)
  iPad'inde kullanmak içindir.
  E-posta adresine gelen 6 haneli kodla (şifre yoktur) ya da istersen Apple ile giriş, Google veya
  GitHub ile girersin.
- **Apple, Google ya da GitHub ile giriş.** Yalnız doğrulanmış e-posta adresini ve o hizmetin sana
  verdiği kullanıcı kimliğini alırız; bu, girişi Netloom hesabına bağlar. Aynı doğrulanmış adres
  aynı hesaptır. GitHub'dan birincil ve doğrulanmış adresini bir kez okuruz; erişim belirteci
  saklanmaz. Apple ile girişte adresini gizleyebilirsin (Apple o zaman bize bir aktarma adresi
  verir). Apple ayrıca bir belirteç verir; onu şifreli saklar ve yalnız hesabını sildiğinde Apple ile
  giriş bağını Apple'da sonlandırmak için kullanırız. Bu hizmetler girişi kendi gizlilik
  politikalarına göre yürütür.
- **Ne, neden saklanır.** Giriş yapılmış bir hesap için lisans sunucumuz e-posta adresini, planını
  (Pro, öğrenci, anahtar ya da ücretsiz) ve tarihlerini, girişte kullandığın hizmetleri (yukarıdaki
  gibi), giriş yapılan her cihaz için de bir oturumu (yalnız özet olarak) ve cihaz türünü ("iPad")
  saklar. Kullandığın bir anahtar yalnız özet olarak, ait olduğu e-posta adresiyle saklanır. Bunlar
  yalnız lisansını sağlamak için kullanılır; pazarlama, analiz ya da takip için kullanılmaz,
  satılmaz, paylaşılmaz.
- **Kısa ömürlü veriler.** Giriş kodları ve süren bir girişin tek kullanımlık verileri yalnız özet
  olarak saklanır ve en geç 10 dakikada geçersiz olur. Kötüye kullanımı önlemek için sunucu IP
  adresi ve e-posta adresi başına istek sayar; bunları yalnız tuzlanmış özet olarak tutar ve en geç
  bir gün içinde siler.
- **Hizmet sağlayıcılar.** Lisans sunucusu Cloudflare'de (Workers ve D1) çalışır. Kod e-postaları
  Seyhan Labs'in bir Gmail adresinden, Google'ın e-posta hizmetiyle gider. Apple, Google ya da
  GitHub yalnız onlarla giriş yaparsan, ödeme sağlayıcısı da yalnız web sitesinden satın alırsan
  işin içine girer.
- **Verilerini silmek.** Uygulamada Netloom Pro → Hesabı sil ya da web sitesindeki hesap sayfasında
  Hesabı sil: e-posta adresin, oturumların, giriş
  bağların ve hesap üzerinden gelen lisanslar sunucudan hemen silinir; Apple ile giriş bağı Apple'da
  sonlandırılır. Kullandığın anahtar serbest kalır. Çıkış yapmak oturumu cihazından ve sunucudan
  kaldırır. App Store satın almaları etkilenmez.
- **Öğrenci lisansı ve anahtarlar** Netloom web sitesinde, e-posta adresine gelen bir kodla ya da
  Google veya GitHub ile girerek alınır. Öğrenci lisansında adres yalnız alan adına göre denetlenir.
  İkisi de yukarıdaki gibi saklanır.

## Netloom web sitesi

Bu bölüm, hesap açabildiğin, öğrenci lisansı alabildiğin, anahtar bağlayabildiğin ve satış açılınca
Pro satın alabileceğin Netloom web sitesi (https://netloom-license.seyhanlabs.workers.dev) için
geçerlidir.

- **Çerez, analiz ve reklam yok.** Web sitesi çerez koymaz; analiz, reklam ya da başka bir üçüncü
  taraf betiği yüklemez. Siteyi barındıran Cloudflare, sayfaları sunmak ve saldırılardan korumak
  için IP adresini kendi gizlilik politikasına göre işler. Seyhan Labs ziyaretlerinin kaydını
  tutmaz.
- **Web sitesindeki hesabın** uygulamadaki hesapla aynıdır; giriş yolları ve saklanan veriler
  yukarıda anlatıldığı gibidir. Tarayıcın oturumu, sen çıkış yapana kadar yerel depolamasında
  (çerezde değil) tutar. Her oturum, tarayıcının ve sisteminin kısa bir adıyla (ör. "Web · Chrome,
  Windows") saklanır; böylece hesap sayfası giriş yapılmış cihazlarını listeleyip onlardan çıkış
  yaptırabilir.
- **Pro'yu web sitesinden satın almak.** Ödemeyi, kayıtlı satıcı (merchant of record) olan ödeme
  sağlayıcımız alır: siparişin satıcısı odur; ödemeyi ve fatura bilgilerini kendi gizlilik
  politikasına göre alır, faturayı keser ve vergiyi öder. Seyhan Labs kart ya da banka bilgilerini
  hiç görmez. Sağlayıcıdan sipariş numarasını, durumunu (ödendi ya da iade edildi) ve satın alırken
  kullandığın e-posta adresini alırız. Pro'yu açmak ve iadeleri yürütmek için sipariş numarasını ve
  durumunu hesabınla birlikte saklarız. Sağlayıcının adı web sitesindeki satış koşullarında yazar.
- **Silmek.** Hesabını (web sitesinde ya da uygulamada) silmek onu yukarıda anlatıldığı gibi siler;
  web sitesinden alınan Pro da buna dahildir. Ödeme sağlayıcısı sipariş kayıtlarını vergi
  kanunlarının istediği kadar saklar; biz yalnız sipariş numarasını ve durumunu, artık bir hesaba
  bağlı olmadan tutarız ki sonraki bir iade ya da destek isteği eşleştirilebilsin.

Sorular için: seyhanlabs@gmail.com adresine yaz ya da
https://github.com/HiTAF001/Kicad_IPAD/issues adresinde bir kayıt aç.

Bu politika değişirse yeni hali burada, yeni tarihle yayınlanır.
