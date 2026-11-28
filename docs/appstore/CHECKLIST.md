# App Store'a çıkış — kontrol listesi

Netloom'u App Store'a (önce TestFlight'a) göndermek için gerekenler. Repoda hazır olanlar:
gizlilik bildirimi (`Support/PrivacyInfo.xcprivacy`), gizlilik politikası (`PRIVACY.md`), mağaza
metinleri (`docs/appstore/metadata.md`), imzalı derleyip yükleyen iş akışı
(`.github/workflows/appstore.yml`) ve iPad 13" ekran görüntüleri (`ci-screenshots` dalı).

Hesap, sözleşme ve ödeme adımları senin; anahtarları sohbete yapıştırma, yalnız GitHub
sırlarına gir.

## 1. Apple Developer Program (bir kez)

1. https://developer.apple.com/programs/enroll → Apple ID'nle (iki adımlı doğrulama açık
   olmalı) **Individual / Sole Proprietor** olarak kaydol, yıllık 99 USD.
   - Mağazada satıcı adı olarak **kendi yasal adın** görünür. "Seyhan Labs" adıyla çıkmak için
     şirket (Organization) kaydı ve D-U-N-S numarası gerekir; bu günler/haftalar sürebilir.
   - Onay genelde 24–48 saat.
2. Ücretsiz uygulama için ek sözleşme yok (Free Apps sözleşmesi üyelikle gelir). Ücretli olursa
   App Store Connect → Business'ta Paid Apps sözleşmesi, banka ve vergi bilgisi gerekir.

## 2. Kimlik, cihaz ve uygulama kaydı (bir kez)

1. developer.apple.com → Certificates, Identifiers & Profiles → **Identifiers** → **+** →
   App IDs → App → Explicit Bundle ID: `com.seyhanlabs.netloom`, açıklama: Netloom.
2. Aynı yerde **Devices** → **+** → iPad'ini ya da iPhone'unu ekle (UDID'yi Sideloadly gösterir).
   Otomatik imzalama en az bir kayıtlı cihaz ister.
3. https://appstoreconnect.apple.com → Apps → **+** → New App: iOS, ad **Netloom** (alınmışsa
   "Netloom PCB"), birincil dil English (U.S.), Bundle ID `com.seyhanlabs.netloom`, SKU `netloom`.
4. Users and Access → **Integrations** → App Store Connect API → Team Keys → **+**: ad
   "GitHub Actions", erişim **Admin** (bulut imzalama için gerekli). `.p8` dosyasını indir
   (yalnız bir kez indirilebilir). Key ID ve sayfanın üstündeki Issuer ID'yi not et.

## 3. GitHub sırları (bir kez)

github.com/HiTAF001/Kicad_IPAD → Settings → Secrets and variables → Actions →
**New repository secret**:

| Ad | Değer |
|---|---|
| `APPLE_TEAM_ID` | developer.apple.com → Account → Membership details → Team ID (10 karakter) |
| `ASC_KEY_ID` | API anahtarının Key ID'si |
| `ASC_ISSUER_ID` | Issuer ID |
| `ASC_KEY_P8` | `.p8` dosyasını Not Defteri'nde aç, bütün metni (BEGIN/END satırları dahil) yapıştır |

## 4. Derle ve yükle (her sürümde)

1. GitHub → **Actions** → **App Store** → **Run workflow** → `device_family` = `2` (yalnız iPad).
   - iPhone'u sonra eklemek serbest, ama iPhone'lu yayınlanan bir uygulamadan iPhone
     desteği kaldırılamaz. iPhone'lu gönderirsen iPhone ekran görüntüleri de gerekir.
2. ~15 dakika sonra iş yeşilse derleme App Store Connect → **TestFlight**'ta görünür (işlenmesi
   15–30 dk). Uyarı/hata olursa bana söyle; iş akışının imzalı kısmı hesap olmadan
   denenemedi, ilk çalıştırmada düzeltme gerekebilir.
3. TestFlight → Internal Testing → kendini ekle, iPad'e TestFlight uygulamasını kur, dene.

## 5. Mağaza sayfası ve inceleme

1. App Store sekmesi: `docs/appstore/metadata.md`'deki metinleri İngilizce ve Türkçe sayfalara
   yapıştır, ekran görüntülerini yükle (iPad 13", 2064 × 2752).
2. **App Privacy** → Data Not Collected (Netloom Pro'nun hesabı açılınca değişir, bkz. 6). **Age Rating** → hepsi "None" → 4+. Fiyat: Free.
3. **Digital Services Act (AB):** App Store Connect "trader" durumunu sorar. Gelir elde
   etmeyen bireysel geliştirici olarak "not a trader" seçilebilir; "trader" seçersen adres,
   telefon ve e-posta AB'de herkese görünür. AB dışında kalmak da mümkün (Availability).
4. Build'i seç → **Add for Review** → **Submit**. İnceleme genelde 24–48 saat. Onaydan sonra
   elle ya da otomatik yayınla.

## 6. Netloom Pro (uygulama içi satın alma ve hesap) — bir Pro özelliği hazır olunca

Kod hazır ama kapalı (`project.yml` → `NetloomProEnabled: false`): Apple, hiçbir şey açmayan bir
uygulama içi satın almayı reddeder. Açmadan önce:

1. **Paid Apps sözleşmesi:** App Store Connect → Business → Paid Apps; banka hesabı ve vergi
   formları (W-8BEN). Onaylanmadan satın alma test bile edilemez.
2. **Ürün:** App Store Connect → uygulama → Monetization → In-App Purchases → **+** →
   Non-Consumable, Product ID `com.seyhanlabs.netloom.pro` (koddaki ve `Support/Netloom.storekit`
   ile aynı), Reference Name "Netloom Pro (lifetime)", fiyat, İngilizce + Türkçe ad/açıklama,
   inceleme için Pro ekranının görüntüsü (CI'daki `33-netloom-pro`). İlk ürün uygulamanın bir
   sürümüyle birlikte incelemeye gönderilir.
3. **Lisans sunucusu:** `server/license/README.md` → Kurulum ve yayın. Sonra `project.yml`'de
   `NetloomLicenseServer` (https adresi) ve `NetloomLicensePublicKeys` (açık anahtar) doldur.
   E-posta sağlayıcının adını `PRIVACY.md`'deki "Service providers" maddesine yaz ve
   "not available yet" başlıklarını kaldır.
4. **App Privacy** (App Store Connect) "Data Not Collected"tan şuna döner: Contact Info → **Email
   Address** ve Identifiers → **User ID** (hesap kimliği); ikisi de App Functionality, kullanıcıya
   bağlı (Linked), takip yok. Aynısını `Support/PrivacyInfo.xcprivacy` →
   `NSPrivacyCollectedDataTypes`'a ekle (`NSPrivacyCollectedDataTypeEmailAddress`,
   `NSPrivacyCollectedDataTypeUserID`, linked true, tracking false, purpose
   `NSPrivacyCollectedDataTypePurposeAppFunctionality`). Gizlilik politikası adresi değişmez.
5. **İnceleme hesabı:** sunucuda `REVIEW_EMAIL` (wrangler.toml) ve `REVIEW_CODE` (sır, 6 rakam)
   ayarla, yönetici ucuyla bu adrese Pro ver. App Review Information → Sign-in required: kullanıcı
   adı = `REVIEW_EMAIL`, parola alanına kodu yaz; notlara "Netloom Pro → Account → Send code, then
   enter the code above; no email is sent to this address" yaz. Bu adrese e-posta gitmez.
6. **Kurallar:** uygulamada web satışına ya da öğrenci sayfasına bağlantı/yönlendirme yok
   (3.1.1); dışarıda alınmış lisans yalnız girişle gelir ve aynı Pro App Store'da da satılır
   (3.1.3(b)); hesap uygulamadan silinebilir (5.1.1(v)); "Restore purchases" düğmesi var. Giriş
   kendi e-posta kodumuzla olduğu için "Sign in with Apple" zorunlu değil (4.8 yalnız üçüncü taraf
   girişlerde ister).
7. Sonra `NetloomProEnabled: true`, sürüm numarasını artır, TestFlight'ta Sandbox hesabıyla satın
   al / geri yükle / giriş / çıkış / hesap silmeyi dene.

## Dikkat

- Ad, alt başlık ve anahtar kelimelere "KiCad" yazma (marka; inceleme reddi sebebi olabilir).
  Açıklamada dosya biçimi olarak geçmesi ve sondaki marka notu yeterli.
- Lisans: kaynak GPL, ama bütün telif Seyhan Labs'ta olduğu için App Store dağıtımı serbest
  (`COPYRIGHT.md`). Dışarıdan katkı alınırsa CLA şart (`CONTRIBUTING.md`).
- Her yüklemede build numarası iş akışının çalışma numarasıdır (otomatik artar); sürüm
  numarası `project.yml`'deki `MARKETING_VERSION`.
