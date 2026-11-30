# Faz 9 — Datasheet'ten kütüphane (Netloom Pro'nun ilk özelliği)

Son güncelleme: 2026-11-29 (akşam). Durum: 9a (çekirdek üreticiler) ve 9b (oracle) bitti, ctest + çeviriler
hazır; 9c–9e (uygulama) kodu yazıldı (`App/PartMaker.swift`, `App/DatasheetImport.swift`), Windows'ta
derlenmedi — CI (macOS) derleyecek. Fatih'in cevaplarıyla (aşağıda) SOT-223, TO-252/263/268 (DPAK) ve
R/C/L çip pasifler + el lehimi (uzun pad) seçeneği eklendi. Hiçbiri commit edilmedi.

## Amaç

Kullanıcı bir entegrenin datasheet'ini (PDF) açar; Netloom pin tablosunu ve paket ölçülerini
çıkarır, kullanıcı tabloyu düzeltir, Netloom KiCad'in açabildiği bir **sembol** (`.kicad_sym`) ve
**footprint** (`.kicad_mod`) üretip projenin kütüphanesine ekler. Örnek: 74HC595'in TI datasheet'i →
`74HC595` sembolü (16 pin, VCC/GND üstte/altta, girişler solda, çıkışlar sağda) +
`SOIC-16_3.9x9.9mm_P1.27mm` footprint'i.

## Parçalar

### 9a — Çekirdek: deterministik üreticiler (C++17, `core/src/fpgen.*`, `core/src/symgen.*`)

Yapay zekâ yok; aynı girdi her zaman aynı dosyayı verir. Uygulama, `kpcli` ve testler aynı kodu
kullanır.

- **Footprint üreticisi** (`GenerateFootprint`): paket ailesi + datasheet ölçüleri (min/maks) →
  `.kicad_mod` (KiCad 9 biçimi, KiCad 9/10 açar).
  - Aileler: **SOIC / SOP**, **SSOP / TSSOP / MSOP / VSSOP** (gullwing, iki sıra), **SOT-23 / SC-70**
    (3/5/6/8), **QFP / LQFP / TQFP** (gullwing, dört kenar), **QFN / DFN / SON** (dört / iki kenar,
    isteğe bağlı termal pad), **DIP** (THT, 2.54 mm), **SOT-223** (bir yanda bacaklar, karşıda tab),
    **TO-252 / TO-263 / TO-268 / ATPAK** (DPAK / D²PAK / D³PAK: datasheet'in land pattern'i),
    **R / C / L çip** (01005 … 4020, KiCad kütüphanesinin boyut tabloları ya da elle ölçü).
  - Land pattern: IPC-7351B, tolerans RMS yığılmasıyla:
    `Zmax = Lmin + 2·Jt + √(CL² + F² + P²)`, `Gmin = Smax(RMS) − 2·Jh − √(CS(RMS)² + F² + P²)`,
    `Xmax = Wmin + 2·Js + √(CW² + F² + P²)`; `S = L − 2T`, `CS(RMS) = √(CL² + 2·CT²)`.
    F (üretim) = 0.10 mm, P (yerleştirme) = 0.05 mm; Z, G, X 0.05 mm'ye yuvarlanır.
  - Yoğunluk seviyesi A (en çok) / B (orta, varsayılan) / C (en az): IPC-7351B tablo 3-2, 3-3
    (gullwing, pitch ≤ 0.625 mm için ayrı yan değerleri), 3-15 (QFN/DFN).
  - Termal pad ile iç pad'ler arasında en az 0.2 mm (gerekirse pad'ler dışarı kısalır).
  - Lehim pastası termal padde parçalara bölünür: varsayılan alan oranı %65, açıklık en çok
    ~1.3 mm (ya da `ep_paste_grid` ile nx × ny); açıklıklar 0.01 mm'ye yuvarlanmış adımla ortalanır
    (KiCad kütüphane üreticisinin kuralı: yarım değerde çifte yuvarlama).
  - Çizimler KiCad Kütüphane Kuralları'na (KLC) göre: silk 0.12, fab 0.10, courtyard 0.05 mm;
    courtyard pad/gövdeden 0.25 mm (B), 0.01 mm ızgaraya dışa doğru; pin 1 işareti; fab'da
    pahlı gövde ve `${REFERENCE}`.
  - Ad KiCad'in adlandırmasıyla: `SOIC-8_3.9x4.9mm_P1.27mm`, `QFN-16-1EP_3x3mm_P0.5mm_EP1.7x1.7mm`.
- **Sembol üreticisi** (`GenerateSymbol`): pin listesi (numara, ad, elektriksel tür, taraf,
  gizli/birleşik) → `.kicad_sym`.
  - KLC: 100 mil (2.54 mm) ızgara, pin boyu 100 mil, yazı 1.27 mm, gövde dikdörtgen + arka plan
    dolgusu; güç pinleri üst/alt, girişler sol, çıkışlar sağ (taraf verilmezse türden çıkarılır).
  - Aynı adlı güç pinleri (ör. birden çok GND) tek konumda üst üste yığılır (KiCad'in "stacked
    pins" düzeni).
  - Alanlar: Reference (`U`), Value, Footprint (`Lib:Ad`), Datasheet, Description, ki_keywords,
    ki_fp_filters.
  - Var olan bir `.kicad_sym` kütüphanesine sembol ekleme / değiştirme; `fp-lib-table` ve
    `sym-lib-table`'a satır ekleme.
- C arayüzü (`kpcore.h`, Phase 9 bloğu): girdi JSON (Swift `Codable` → JSON → çekirdek), çıktı metin
  + hata. `kpcli fpgen`, `kpcli symgen` komutları; ctest testleri.

### Girdi biçimi (JSON; uygulama, `kpcli` ve testler aynısını kullanır)

Paket (`kpcli fpgen paket.json çıktı.kicad_mod`, `kp_libgen_footprint`). Ölçüler mm; her ölçü tek
sayı (toleranssız), `[min, maks]`, `[min, nom, maks]` ya da `{"min":…, "nom":…, "max":…}` /
`{"nom":…, "tol":…}` olabilir:

```json
{"family": "SOIC", "pins": 8, "pitch": 1.27,
 "body_x": [3.8, 4.0], "body_y": [4.8, 5.0],
 "lead_span_x": [5.8, 6.2], "lead_length": [0.4, 1.27], "lead_width": [0.31, 0.51]}
```

- `family`: SOIC, SO, SOP, SSOP, TSSOP, MSOP, VSSOP, HTSSOP, HSOP, TSOP-II, SOT-23, TSOT-23, SC-70,
  SOT-323/353/363, QFP, LQFP, TQFP, VQFP, HTQFP, MQFP, DFN, SON, VSON, WSON, USON, TDFN, UDFN, QFN,
  VQFN, WQFN, UQFN, TQFN, HVQFN, DIP, PDIP, CDIP, SOT-223, TO-252 (DPAK), TO-263 (D2PAK, DDPAK),
  TO-268 (D3PAK), ATPAK, R / C / L (RESISTOR, CAPACITOR, INDUCTOR).
- Çip: `size` ("0603", "0603_1608" ya da "0603_1608Metric") tablodan gövdeyi ve ucu doldurur; yoksa
  `body_x` (boy), `body_y` (en), `lead_length` (uç boyu) ya da `terminal_spacing` (uçlar arası boşluk).
- SOT-223: `pins` bacak sayısı (tab hariç), `tab_width` gerekli, `tab_pin` (varsayılan bacak + 1).
- TO-252 tarzı: `pins` bacak sayısı; `lead_pad` [boy, en], `tab_pad` [boy, en], `land_length`
  (bacak ucundan tab ucuna) datasheet'in önerdiği land pattern; boş bırakılırsa bacak sayısı ve adım
  serinin KiCad'deki bir çeşidine uyuyorsa onunki. `cut_centre` (orta bacak kesik, numarasını tab
  alır), `tab_pin`, `paste_gutter` (0.3), `tab_project`, `tab_width` / `tab_length` (fab çizimi).
- `hand_solder`: true → el lehimi için uzun pad (aşağıda).
- `pins` (toplam) ya da `pins_x` / `pins_y` (kenar başına konum); `deleted_pins` (boş konumlar).
- Gullwing: `lead_span_x` (uçtan uca; QFP'de `lead_span_y` de), `lead_length` (ayak), `lead_width`.
  No-lead: `lead_length` / `lead_width` uç ölçüleri, `pull_back`. Termal pad: `ep_x`, `ep_y`,
  `ep_paste_grid` [nx, ny], `paste_coverage`. DIP: `row_spacing` (7.62), `drill` (0.8), `pad_diameter`.
- `density`: A / B (varsayılan) / C; `name`, `description`, `tags` boşsa ölçülerden üretilir.

Sembol (`kpcli symgen pinler.json çıktı.kicad_sym`, `kp_libgen_symbol`):

```json
{"name": "74HC595", "footprint": "Package_SO:SOIC-16_3.9x9.9mm_P1.27mm", "datasheet": "…",
 "description": "…", "keywords": "…", "fp_filters": "SOIC*3.9x9.9mm*",
 "pins": [{"number": "10", "name": "~SRCLR", "type": "input"},
          {"number": "16", "name": "VCC", "type": "power_in", "side": "top"}]}
```

- `type`: KiCad'in 12 elektriksel türü ya da eşanlamlıları (in, out, io, tristate, power, gnd …);
  `side` (left/right/top/bottom) boşsa türden; `shape` (line, inverted, clock …); `hidden`.
- `~X`, `/X`, `X#` adları üst çizgili `~{X}` olur. Yön belli olmayan pinler sırayı koruyarak
  sola (ilk yarı) ve sağa dağılır; aynı adlı güç pinleri üst üste konur, fazlası gizli + pasif.
- Örnekler: `samples/libgen/*.json` (ctest `libgen_roundtrip`).

### 9b — Oracle: KiCad 10 kütüphanesiyle karşılaştırma

**Footprint** (`tools/oracle/libgen_cases.py` + `libgen_compare.py`, KiCad'in python.exe'siyle).
Girdi KiCad kütüphane üreticisinin paket verisi (kicad-library-tools `data/package`, gullwing +
no_lead YAML'ları): 417 paket Netloom tanımına çevrilir (170'i KiCad'e özgü seçenekler —
özel pad ölçüsü, pahlı köşe pinleri, maske boyutu … — yüzünden atlanır), `kpcli fpgen` ile
üretilir ve KiCad 10 kütüphanesindeki aynı adlı footprint'le pcbnew üzerinden karşılaştırılır
(KiCad'in dosyayı okuyabildiği de böylece sınanır). DIP için 4 yerleşik örnek.

2026-11-29 sonucu (388 footprint: 112 SOP ailesi, 112 QFN, 54 QFP, 24 SOIC, 36 DFN/SON, 11 SOT,
4 DIP, 35 diğer):
- pad'ler birebir (numara, tür, şekil, katman; konum, boyut, köşe oranı, delik, pasta ≤ 1 µm):
  **382 / 388**; courtyard kutusu ≤ 0.01 mm: **387 / 388**; fab (gövde) kutusu: **388 / 388**.
- Kalan 6 fark açıklandı: 4 QFN KiCad'e özgü `heel_reduction` (pad'i gövde tarafından kısaltma)
  kullanıyor; TSSOP-14_4.4x5mm ve SOT-23'te KiCad'in kurulu kütüphanesi verinin eski hâlinden
  üretilmiş (aynı ölçülü TSSOP-16 birebir tutuyor).
- Bilinçli fark: silk ekranda pin 1 işaretinin yeri (KiCad ok yerleşimi için ayrı bir arama
  algoritması kullanıyor) ve gövde çizgisinin pad'e yakın yerde kesilmesi (KiCad dışarı itiyor);
  ikisi de görünüş, pad / courtyard etkilenmiyor.

**Yeni aileler** (2026-11-29 akşam; `libgen_cases.py --chips <SMD_2terminal_chip_molded> --dpak
<DPAK_config.yaml>`, KiCad üreticisinin verisi; karşılaştırma `Resistor_SMD`, `Capacitor_SMD`,
`Inductor_SMD` ve `Package_TO_SOT_SMD` kütüphanelerine). Tam koşu: 481 footprint, pad'ler birebir
**475 / 481** (6 fark yukarıdaki eski 6'sı), courtyard 480 / 481, fab 481 / 481.
- Çip R / C / L: 38 boyut + 38 el lehimi çeşidi — pad'ler **76 / 76** birebir, ad **76 / 76**
  (`R_0603_1608Metric`, `R_0603_1608Metric_Pad0.98x0.95mm_HandSolder`). KiCad'in kayan nokta adımları
  ve Python'un yarıda çifte yuvarlaması (`round`) aynen izlendi: el lehimi adı pad ölçüsünü taşıyor,
  son hane önemli. 01005 / 0201'de ayrı pasta açıklıkları (%90, merkezden 0.05 mm uzak).
- TO-252 / TO-263 / TO-268 / ATPAK: 17 çeşit (kendi numaralı tab `_TabPin4`, orta bacağa bağlı
  tab `_TabPin2`, orta bacak kesik `TO-252-2`) — pad'ler **17 / 17**, ad **17 / 17**, courtyard
  17 / 17. Tab pastası 2 × 2 açıklık (aralık 0.3 mm). Karşılaştırma betiği aynı numaralı iki pad'i
  (tab + orta bacak) en yakın konumla eşliyor.
- SOT-223: KiCad'in SOT-223'ü üreticiyle değil elle çizilmiş ("pcbnew"), oracle'da karşılığı yok;
  bizimki bacaklar ve tab için IPC gullwing (ör. 6.7–7.3 açıklık, 0.75–1.1 ayak → bacak padi
  1.975 × 0.95, x = ∓3.0125; KiCad'in elle çizdiği 2 × 1.5, x = ∓3.15). ctest örneği `sot223.json`.
- Ad eşleşmesi IC'lerde 78 / 388: KiCad'in verisindeki ad önekleri (SOP-, SO-, JEITA_, HSOP-, SSOP-4
  …) bizde aile adına (SOIC-…) iniyor; pad'ler aynı, yalnız ad farklı.

**El lehimi kuralı** (`hand_solder`, Fatih: "uzun pad olsun"):
- Çipler: KiCad'in `_HandSolder` kuralı — Z + 0.35 mm (pad dışa uzar), ad `_Pad{x}x{y}mm_HandSolder` (pad ölçüsü, 2 hane).
- IC'ler (gullwing, no-lead, SOT-223): toe hedefi en az A seviyesininki (en çok) + Z + 0.35 mm;
  heel, side ve courtyard seçilen yoğunlukta kalır. Ad sonuna `_HandSolder`.
- TO-252 tarzı: bacak padleri 0.35 mm dışa uzar (tab padi datasheet'teki gibi).
- Örnek SOIC-8 (3.9 mm): pad 1.95 × 0.6 → 2.325 × 0.6, x = −2.475 → −2.6625.

**Sembol** (`tools/oracle/symgen_check.py`, sistem python'u). 16 KiCad sembol kütüphanesinden
(74xx, 4xxx, arayüz, regülatör, op-amp, sensör, EEPROM, zamanlayıcı, ATtiny / ATmega / STM32F0,
motor sürücü, seviye çevirici) tek birimli her sembolün pin listesi iki kez üretilir (kenarları
Netloom seçer / KiCad'in kenarları verilir), hepsi `kicad-cli sym upgrade` ile KiCad'e okutulup
yeniden yazdırılır ve kontrol KiCad'in yazdığı dosyada yapılır: pinler istenenlerle aynı
(numara, ad, tür, şekil, gizli), her pin ucu 2.54 mm ızgarada ve gövdeye değiyor, üst üste pin
yok (yalnız aynı adlı güç pinleri), verilen kenara uyuluyor.
2026-11-29: 1574 sembol × 2 = 3148 üretim, 51 878 pin — **3148 / 3148 sorunsuz**.

### 9c — Uygulama: elle tablo (SwiftUI)

- "Yeni parça" sayfası: paket seçimi + ölçü alanları (min / nom / maks), pin tablosu (numara, ad,
  tür, taraf), canlı footprint önizlemesi (`kp_footprint_preview`) ve sembol önizlemesi.
- Tablo doğrulaması: pin sayısı = paketin pin sayısı, yinelenen numara, boş ad, termal pad.
- "Projeye ekle": `<proje>/<Kütüphane>.pretty/<ad>.kicad_mod`, `<proje>/<kütüphane>.kicad_sym`,
  `fp-lib-table` / `sym-lib-table` satırları (yoksa oluşturulur). Proje klasörü yoksa "Farklı kaydet".

**Yapılan (2026-11-29):** `App/PartMaker.swift` — `PartMakerSheet` (araç çubuğunda "Yeni parça",
`cpu` simgesi): solda form (parça adı, datasheet bağlantısı, paket ailesi, pin sayısı, adım,
min–maks ölçü alanları — aileye göre bacaklı / bacaksız / DIP alanları —, termal pad, pin tablosu,
kütüphane adı), sağda iki önizleme (footprint: `loadFootprintPreview`, sembol: yeni
`LoadedBoard.loadSymbolPreview` → `kp_symbol_preview`). Her değişiklikten 300 ms sonra çekirdek arka
planda yeniden üretir; çekirdeğin hataları (eksik ölçü, yinelenen pin numarası) ve uyarıları önizlemenin
altında görünür, tablo ile paketin pin sayısı uyuşmazsa turuncu not çıkar. "Projeye ekle" klasör
seçtirir (`fileImporter`, `.folder`), `PartInstaller` dosyaları yazar ve tablolara `${KIPRJMOD}/...`
satırı ekler; aynı adlı satır başka yeri gösteriyorsa hiçbir şey yazmadan reddeder. Ayrı "Farklı
kaydet" yok: her zaman bir klasör seçilir. CI: `shoot 34-new-part` (`-NetloomPanel newpart`, dolu
74HC595 / SOIC-16 formu).

Yeni aileler formda (2026-11-29): paket seçicide SOT-223, TO-252 (DPAK), TO-263 (D²PAK), TO-268 (D³PAK)
ve çip direnç / kondansatör / bobin. Çipte boyut seçici (aileye göre KiCad'in boyutları + "Özel
boyut": gövde boyu, eni, uç boyu); SOT-223'te bacak sayısı (tab hariç), tab genişliği, tab pin
numarası; TO-252 tarzında bacak sayısı, adım (boş = otomatik), "orta bacak kesik", tab pin numarası,
bacak padi ve tab padi (boy × en), land pattern uzunluğu, gövde (bacak yönünde / dik) — hepsi boş
bırakılabilir, seri verisi doldurur. DIP dışındaki her pakette "El lehimi (uzun padler)" anahtarı.
Seçici elle değişince tür değişiyorsa pin sayısı / adım o türün olağan değerine döner (datasheet
içe aktarma aileyi doğrudan yazar, etkilenmez). Pin tablosu uyarısı ve "n satır yap" düğmesi
footprint'in pad numarası sayısına göre (tab bir bacağın numarasını paylaşabilir; çekirdekteki
`padNumbers` ile aynı kural). Datasheet modelinin aile listesine SOT-223, TO-252, TO-263 eklendi;
TO-252 tarzında modelin okuduğu gövde ölçüleri yazılmaz (eksenler farklı, seri verisi kalır).
ui.tsv'ye 18, core.tsv'ye 8 satır (11 dil); `--check` ok (475 UI + 365 çekirdek metni).

### 9d — Uygulama: datasheet içe aktarma + cihaz üstü yapay zekâ (Pro)

- PDFKit ile datasheet açılır; sayfaların metni (`PDFPage.string`) çıkarılır.
- Aday sayfalar anahtar kelimeyle bulunur ("Pin Configuration", "Pin Functions", "Terminal
  Functions", "Package", "Mechanical Data", "Dimensions" ...); kullanıcı sayfayı değiştirebilir.
- Apple Foundation Models (iOS 26, `import FoundationModels`): `LanguageModelSession` +
  `@Generable` yapılar (`ExtractedPin`, `ExtractedPackage`) ile yapılandırılmış çıkarım.
  Modelin bağlam penceresi küçük (~4096 belirteç): sayfa sayfa / parça parça sorulur, sonuçlar
  birleştirilir. Ağ yok, veri cihazdan çıkmaz (gizlilik etiketi değişmez).
- `SystemLanguageModel.default.availability` uygun değilse (Apple Intelligence yok / kapalı / model
  inmemiş): PDF yine açılır, sayfa yan yana gösterilir, tablo elle doldurulur (ya da metin
  yapıştırılır ve basit kural tabanlı ayrıştırıcı denenir).
- Çıkarım her zaman **öneri**dir: tablo kullanıcı onayı olmadan kütüphaneye yazılmaz; şüpheli
  satırlar (tür belirsiz, ölçü aralık dışı) işaretlenir.
- Derleme: `#if canImport(FoundationModels)` + `@available(iOS 26, *)`; uygulama iOS 16'da açılmaya
  devam eder. Bu kısmın gerçekten derlenmesi için CI'nin Xcode 26 seçmesi gerekir (App Store da
  Nisan 2026'dan beri iOS 26 SDK'sı istiyor).

**Yapılan (2026-11-29):** `App/DatasheetImport.swift` — `DatasheetSheet` (yeni parça sayfasında
"Datasheet'ten", yalnız `featureEnabled` iken görünür). PDF seçilir, sayfalar pin tablosu / paket
çizimi puanına göre sıralanır, sayfa PDFKit ile yanda gösterilir. "Bu sayfayı oku": kural tabanlı
satır okuyucu (`numara ad [tür]` satırları, tür sütundan ya da addan — VCC/GND → power_in, NC →
no_connect). "Apple Intelligence ile oku" (yalnız `availability == .available`): `@Generable`
`ModelPinTable` / `ModelPackage`, en iyi 3 pin sayfası ve 2 paket sayfası, 4000 karakterlik parçalar,
her parça yeni oturum. Sonuç formu doldurur ve formun başında "datasheet'ten okundu, her satırı
kontrol edin" uyarısı çıkar; kullanıcı "Projeye ekle"ye basmadan hiçbir şey yazılmaz. Cihazın
durumuna göre not (Apple Intelligence yok / kapalı / model iniyor). Eksik: şüpheli satırları tek tek
işaretleme yok (yalnız genel uyarı); metin yapıştırma yok.

### 9e — Pro kilidi ve yayın

- `LicenseStore.isPro` ile kilit; `NetloomProEnabled` bu özellik bitip App Review'a hazır olunca
  açılır (o zamana kadar `false`). Kilitli durumda Pro sayfasına yönlendiren açıklama.
- CI ekran görüntüleri: yeni parça sayfası, datasheet içe aktarma (`-NetloomPro YES`).
- Yeni arayüz metinleri `tools/i18n/ui.tsv`'ye 11 dilde.

**Yapılan (2026-11-29):** datasheet sayfası `!licence.isPro` iken kilit ekranı gösterir ("Datasheet
okuma Netloom Pro'nun bir parçası; elle doldurma ücretsiz kalır"); elle form herkese açık.
`NetloomProEnabled: false` değişmedi — üretim derlemesinde "Datasheet'ten" düğmesi hiç görünmez.
ui.tsv'ye 72 satır (11 dil), `generate.py --check` ok (457 UI + 357 çekirdek metni).

## Sıra

1. ~~9a footprint üreticisi + ctest → 9b oracle (footprint)~~ — bitti.
2. ~~9a sembol üreticisi + kütüphane yazma yardımcıları + ctest → 9b sembol oracle'ı~~ — bitti.
3. ~~9c elle tablo sayfası → 9d PDF + YZ → 9e~~ — kod yazıldı; CI derlemesi ve iPad'de deneme bekliyor.
4. ~~Yeni aileler: SOT-223, DPAK, pasifler + el lehimi~~ — çekirdek, oracle, ctest, form bitti.
5. CI'de Xcode 26 seçimi (Foundation Models kısmı ancak o zaman derlenir), gerçek datasheet'lerle
   (TI, ST, Microchip) deneme; bulut çıkarım kararı (cevap 3); dosyadan KiCad parçası içe aktarma
   (cevap 4).

## Cevaplar (Fatih, 2026-11-29)

1. **Ücretsiz / Pro ayrımı uygun:** elle tablo + üreticiler ücretsiz, datasheet okuma Pro.
2. **"Bu kılıfları da yap":** SOT-223, TO-252 / TO-263 (DPAK), pasifler — yapıldı (yukarıda).
3. **Bulut çıkarım:** önce konuşulacak; kod yok. Öneri: kendi Worker'ımız aracı olur (anahtar
   Worker sırrı, uygulamada yok), yalnız kullanıcının seçtiği sayfaların metni gider (PDF'in tamamı
   değil), her kullanımda onay, yalnız Pro, lisans başına günlük sınır; App Review 5.1.2 açıklaması
   ve gizlilik etiketi değişir. Sağlayıcı, bütçe ve sınırlar Fatih'in kararı.
4. **SnapEDA indirmesi:** SnapEDA (SnapMagic) kullanım koşulları (snapeda.com/about/terms, 2026-11-29
   okundu) otomatik erişimi / toplu indirmeyi yazılı izin olmadan yasaklıyor, dosyaları başka bir
   yazılımın içinde dağıtmayı yasaklıyor; dosyalar CC BY-SA 4.0 + "Design Exception" ile kendi
   kartında kullanılabiliyor; doğruluk garantisi yok. Sonuç: doğrudan entegrasyon (indirme, arama)
   anlaşma olmadan yapılmaz. Öneri: kullanıcının kendi indirdiği KiCad zip / `.kicad_mod` /
   `.kicad_sym` dosyasını Dosyalar'dan içe aktarma (biz dağıtmıyoruz), içe aktarırken KLC / DRC
   kontrolü.
5. **El lehimi: "uzun pad olsun tabii ki"** — yapıldı: `hand_solder` (kural 9b'de).

## Açık sorular (eski liste, yukarıda cevaplandı)

1. **Ne ücretsiz, ne Pro?** KiCad'de footprint sihirbazı (SOIC/QFN/DIP...) ve sembol düzenleyici var.
   Kuralın ("KiCad eşdeğeri ücretsiz") gereği öneri: elle tablo + üretici **ücretsiz**, datasheet'ten
   yapay zekâyla çıkarım **Pro**.
2. **Önce hangi paketler?** Öneri: SOIC, TSSOP/SSOP/MSOP, SOT-23, QFN/DFN, DIP (yapılıyor); sonra
   QFP (LQFP/TQFP), SOT-223 / TO-252 (DPAK), 0402–1206 pasifler, BGA en son.
3. **Apple Intelligence olmayan iPad'ler:** YZ yalnız destekli cihazlarda (M1 ve sonrası iPad'ler,
   A17 Pro iPad mini), diğerlerinde elle tablo. Bu Pro'nun değerini düşürür mü, yoksa ileride
   isteğe bağlı bulut çıkarım (kendi sunucumuz, kullanıcı onayıyla) eklensin mi?
4. **SnapEDA / Ultra Librarian indirmesi:** sonraya (API anahtarı, kullanım koşulları, lisans) —
   uygun mu?
5. **Varsayılan yoğunluk:** IPC B (KiCad kütüphanesi de B) — el lehimi için "HandSoldering"
   (A seviyesi / uzun pad) seçeneği de olsun mu?
