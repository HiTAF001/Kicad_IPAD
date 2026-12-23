# Faz 10 — KiCad'in bütün araçları Netloom'da (plan)

Tarih: 2026-11-29. Durum: plan. Fatih ilk iş olarak **fabrika çıktılarını** seçti; 9. bölümün 1–5.
maddeleri `phase10-fab` dalında yapıldı (bayat bölge uyarısı uygulamada). 6 (IPC-D-356) ve 7
(şemadan BOM) açık.

Fatih'in isteği: KiCad ana penceresindeki araçların hepsi Netloom'da olsun. "Eklenti ve İçerik
Yöneticisi"nden yalnız **fabrikaya uygun çıktılar** isteniyor. Karar (CLAUDE.md, Netloom Pro): KiCad'in
yaptığı her şey ücretsiz çekirdekte. Bu yüzden bu fazdaki bütün araçlar **ücretsiz** olacak. Pro yalnız
KiCad'de olmayan şeyler için (ilk Pro özelliği datasheet → kütüphane, Faz 9).

Durum bilgileri tahmin değil: `kpcore.h`'deki `kp_*` işlevleri, `App/*.swift`'te hangilerinin
çağrıldığı, `core/src/fab.cpp` / `gerber.*` ve README'deki oracle sonuçlarından çıkarıldı (main
`0f8c1ba` + commit edilmemiş Faz 9 dosyaları).

İş büyüklüğü birimi: **S** ≈ 1 oturum, **M** ≈ 2–3 oturum, **L** ≈ 4+ oturum (oracle ile birlikte).

## 1. Özet

| # | KiCad aracı | Netloom'da | Büyüklük (eksikler için) |
|---|---|---|---|
| 1 | Şematik Düzenleyici | **Kısmen var** | L |
| 2 | Sembol Düzenleyici | **Kısmen var**: yalnız üretici (Faz 9, commit edilmemiş) | L |
| 3 | Baskı Devre Düzenleyici | **Büyük ölçüde var** | L (bölge doldurma yüzünden) |
| 4 | Ayak İzi Düzenleyici | **Kısmen var**: üretici + tarayıcı (Faz 9) | L |
| 5 | Gerber Görüntüleyici | **Var** (Faz 5, oracle'lı) | S |
| 6 | Resim Dönüştürücü | **Var** (2026-12-23, footprint olarak) | — |
| 7 | Hesap Araçları | **Var** (2026-12-23, 17 araç) | — |
| 8 | Çizim Sayfası Düzenleyici | **Yok** (varsayılan sayfa yalnız çiziliyor) | M |
| 9 | Fabrika çıktıları | **Var, genel biçimde**; üretici biçimi yok | S–M |

## 2. Araç başına durum ve eksikler

### 1. Şematik Düzenleyici — kısmen var

Var:
- Görüntüleme, KiCad master kurallarıyla netler, seçim, vurgu, arama, alt sayfalar (Faz 6).
- Belge ve undo (`kp_sch_doc_*`). Uygulamada taşı / döndür / aynala / sil / alan düzenle var
  (`kp_sch_edit_move/rotate/mirror/delete/set_field`).
- Update PCB from Schematic (`kp_sch_pcb_plan`, oracle 27/27).
- Çekirdekte hazır ama **uygulamada çağrılmıyor**: `kp_sch_edit_add_wire`, `add_label`,
  `add_junction`, `add_no_connect`, `route`, `set_label_text`.

Eksik:
1. Uygulamada tel / etiket / bağlantı noktası / bağlantısız işareti çizme (çekirdek hazır). **S–M**
2. Sembol kütüphanesi tarayıcısı (`sym-lib-table` + `.kicad_sym`) ve yeni sembol yerleştirme;
   kütüphane sembolünün şemaya gömülmesi (`lib_symbols`). **M**
3. Otomatik numaralama (annotation, `R?` → `R1`). **S**
4. ERC (elektriksel kurallar). **M**
5. ~~Şemadan BOM~~ (2026-12-23): `sch_bom.*`, `kp_sch_bom`, `kpcli bom`, uygulamalarda "Malzeme listesi".
   Oracle `bom_compare.py`: KiCad 10 `sch export bom` ile 177 listenin 174'ü aynı, kalan 3'ü bilinen fark.
6. ~~Hiyerarşik sayfa / pin ekleme, veriyolu çizme~~ (2026-12-23): `kp_sch_edit_add_sheet`,
   `import_sheet_pins`, `add_bus`, `unfold_bus`; `kpcli schedit`; uygulamalarda "Ekle" menüsü ve seçim
   kartı (`SheetViews`). Oracle `sch_sheet_check.py`, ctest `sch_sheet_bus`. Açık: sayfa kutusunun
   boyutunu ve pin yerlerini sürükleyerek değiştirmek, veriyolu takma adları (bus alias) düzenleme.

### 2. Sembol Düzenleyici — ilk sürümü yapıldı (2026-12-23, `phase-library-editors`)

Çekirdek `part_edit.*` + `part_symbol.cpp` (`kp_part_*`, `kpcli part`), iPad `PartEditor*.swift`,
Android `PartEditor*.kt`: pin, çizgi, dikdörtgen, daire, yay, çokgen, yazı; alanlar, birimler,
De Morgan gövdesi, güç sembolü, sıralı kopya, denetim, geri al; değişmeyen her şey bayt bayt aynı.
Kütüphaneden "Kopyasını düzenle", boş sembol, `.kicad_sym` dosyasını doğrudan açma. Oracle:
4.037 sembol, KiCad 10'a karşı 0 fark. Açık: genel / proje `sym-lib-table` ayrımı, dosyaya yeni
sembol ekleme ve dosyadan sembol silme, miras alan sembolün çizimini ayırma. Aşağısı eski durum.

Var (Faz 9, **commit edilmemiş**): `core/src/symgen.*` datasheet verisinden sembol üretir;
`kp_libgen_symbol`, `kp_libgen_put_symbols` (kütüphaneye yazma), `kp_libgen_put_table_row`
(`sym-lib-table`), `kp_symbol_preview` (önizleme); uygulamada `PartMaker.swift`.

Eksik (düzenleyicinin kendisi):
1. `.kicad_sym` kütüphanesini açma, sembol listesi, kayıpsız kaydetme (değişmeyen sembol bayt bayt
   aynı kalmalı; kart/şema belgelerindeki yaklaşımın aynısı). **M**
2. Pin ekle / taşı / sil / numara / ad / tip / yön, grafik (çizgi, dikdörtgen, daire, yay, metin),
   alanlar, birimler (unit) ve De Morgan gövdesi, undo. **M–L**
3. Genel (Netloom paketi + kullanıcının klasörü) ve proje kütüphaneleri ayrımı: `sym-lib-table`
   iki düzeyde. **S**

`symgen` sıfırdan sembol kurar; düzenleyici onun yazıcısını (`sexpr_out.h`) ve önizlemesini
kullanır, kopyalamaz. Önce Faz 9'un commit edilmesi gerekir.

### 3. Baskı Devre Düzenleyici — büyük ölçüde var

Var: görüntüleme, iz/via çizme, kalemle rota, iz genişliği / via düzenleme, DRC (KiCad'e karşı
oracle'lı), footprint ekle / taşı / döndür / sil, ref / değer düzenleme, kart kenarı, yeni kart,
Update PCB.

Eksik (öneri sırasıyla):
1. **Bölge (zone) ekleme ve doldurma.** **Yapıldı** (2026-12-21, `phase-library`): kendi dolgu
   motorumuz (`zone_fill.*`, Clipper2), KiCad 10'un 17 demo kartında alan farkı %0,5 altında;
   bölge ekleme / ayarlar / kenar (`AddZone`, `SetZoneSettings`, `SetZoneOutline`); Android ve iPad'de
   "Bölgeleri doldur", bölge çizme aracı, bölge özellikleri. Ayrıntı `docs/DEVELOPMENT.md`. Açık:
   var olan bölgenin kenarını uygulamada sürükleyerek düzenleme, kesik (cutout) ekleme.
2. Arka yüze yerleştirme (flip). **S–M**
3. Grafik ve metin çizme (serigrafi, Fab, User katmanları). **M**
4. Footprint değiştirme (kütüphane kimliği değişince), KiCad 11 (affine) kartlara yerleştirme. **M**
5. ~~Seçilen yolun uzunluğunu ayarlama~~ (tek uçlu yol, 2026-12-23: `tune.*`, `kp_tuner_*`, `kpcli edit ... tune`,
   uygulamalarda "Uzunluğu ayarla"; oracle `tune_check.py`). Açık: çift uzunluğu ve kayma. İlk plan: KiCad'in "Tune Length"
   aracı gibi. Seçili izin / netin şimdiki uzunluğu zaten görünüyor (`netTrackLength`, seçim
   bilgisinde "Net track length"); eklenecek: hedef uzunluk (elle ya da başka bir netin uzunluğu),
   seçili parçaya menderes (genlik, aralık, köşe biçimi) DRC boşluğunu koruyarak, kalan fark ve
   tolerans göstergesi. KiCad 8+ ayar desenlerini `generated` (`tuning_pattern`) nesnesi olarak
   saklıyor: bunları kayıpsız koru, mümkünse aynı biçimde yaz ki KiCad'de yeniden düzenlenebilsin.
   Sonra diferansiyel çift uzunluk / kayma (skew). Oracle: KiCad 10 `pcbnew` ile net uzunluğu
   (1 µm) + `kicad-cli pcb drc` temiz. **M–L**
6. `.kicad_dru` özel kuralları, diferansiyel çift yönlendirme, 3B görünüm: sonraya. **L**

### 4. Ayak İzi Düzenleyici — ilk sürümü yapıldı (2026-12-23, `phase-library-editors`)

Çekirdek `part_edit.*` + `part_footprint.cpp`; ekranlar sembol düzenleyicisiyle ortak: pad (bütün
türler, şekiller, delik, katmanlar, açıklıklar), çizim, yazı, 3B model yolları, üretim nitelikleri,
sıralı kopya (pad numaraları artar), denetim. Oracle: 50 footprint'te 1.339 düzenleme, pcbnew ile aynı.
Açık: özel (custom) pad şeklini çizerek yapma, karttaki footprint'i yerinde düzenleme, KiCad 5 dosyaları.
Aşağısı eski durum.

Var: `core/src/fpgen.*` (Faz 9, commit edilmemiş; IPC-7351B aileleri: SOIC/SSOP/TSSOP/MSOP,
SOT-23, SOT-223, QFP, QFN/DFN, DIP, DPAK, R/C/L çip, el lehimi), `kp_footprint_preview`,
`kp_fp_lib_table_*`, `FootprintLibrary.swift` (klasörden ve paketten kütüphane tarama).

Eksik:
1. `.kicad_mod` açma ve kayıpsız kaydetme. **S–M** (kart ayrıştırıcısı footprint'i zaten okuyor)
2. Pad ekle / taşı / sil / numara / şekil (yuvarlak köşeli dahil) / delik / katmanlar / pasta ve
   maske payı; grafik, alanlar, ızgara + yakalama; undo. **L**
3. Genel ve proje kütüphaneleri: `fp-lib-table` iki düzeyde, `.pretty` klasörüne kaydetme. **S**

### 5. Gerber Görüntüleyici — var

Var (Faz 5): RS-274X + X2, Excellon (mm/inç, LZ/TZ/ondalık), zip; katmanlar X2'den ya da KiCad /
Protel / Eagle adlarından; makrolar, step-repeat, "clear" polarite. Oracle: KiCad'in kendi
Gerber'leri okunup yeniden yazıldı (serigrafi, kenar, delikler birebir); gerbv örnek dosyaları.

Eksik (küçük): ölçüm aracı, D-kodu / aperture bilgisi, katman renk ve sırası ayarı, yüklenen
setin JLCPCB/PCBWay için eksik katman denetimi (ör. kenar ya da maske yoksa uyar). **S**

### 6. Resim Dönüştürücü — var (2026-12-23)

`core/src/picture.*`: eşik (Otsu), kontur izleme (marching squares, yumuşak kenarda pikselin altında), sadeleştirme
(0,01 mm), delikleri kesikle birleştirme (`Fracture`). Zemin kendiliğinden tanınır: saydam zeminde beyaz logo ve koyu
zeminde açık logo da doğru çıkar. Uygulamalar resmi Fotoğraflar'dan ya da Dosyalar'dan alır, RGBA olarak verir
(`kp_picture_*`; `App/PictureViews.swift`, `ui/PictureViews.kt`); katman: serigrafi, bakır, çıplak bakır, maske
açıklığı; karta ön / arka yüze konur ya da footprint düzenleyicide açılır. 0,15 mm'den ince çizgilerde uyarır.
`kpcli picture`, ctest `picture*`, denetim `tools/oracle/picture_check.py`. Açık: şema sembolü olarak çıktı.

Önceki plan:

KiCad'in `bitmap2component`'i: resim → eşik → kontur → çokgen; çıktı footprint (`fp_poly`,
F.SilkS / F.Mask / F.Cu / User) ya da sembol (`polyline`), ölçek DPI'dan.

Plan: resmi Swift tarafı CoreGraphics ile gri tonlamaya çevirir (çekirdeğe resim çözücü
eklenmez; `tools/stb_image_write.h` yalnız yazar), çekirdek eşik + kontur izleme + sadeleştirme +
delikli çokgenleri KiCad'in istediği "kesilmiş" (fractured) biçime çevirme yapar. potrace GPL'dir
ve Netloom çift lisanslı: **kopyalanmaz**, kendi kontur izleyicimiz yazılır. Masaüstü test için
`kpcli` PGM/PNG okur (PNG için küçük bir ayrıştırıcı ya da test girdisi PGM). **M**

### 7. Hesap Araçları — var (2026-12-23)

Çekirdekte tek yerde: `core/src/calc_tools.*` 17 aracın alanlarını ve hesabını tutar, iki uygulama formu
`kp_calc_tools_json` / `kp_calc_tool_run_json` ile oradan çizer (`App/CalculatorViews.swift`,
`ui/CalculatorViews.kt`); kart açmadan başlangıç ekranından da açılır. `kpcli calc [ARAÇ alan=değer ...]`.
Denetim: `tools/oracle/calc_check.py` aynı standartlardan ayrı yazılmış ikinci bir hesapla karşılaştırır
(zayıflatıcı ve bölücüler devre olarak çözülür); ctest `calc_tools`. Formüller KiCad 10.0'ınkiler (iz için
IPC-2221). Açık: IEC 60664 aralık tabloları, IPC-2152, regülatör listesi kaydetme.
Aşağısı ilk plandır.

KiCad 10 `pcb_calculator` sekmeleri: regülatörler, direnç (seri/paralel), E serileri, renk kodu,
iz genişliği (IPC-2221 / IPC-2152), via, elektriksel aralık, iletim hatları, RF zayıflatıcılar,
kart sınıfları, galvanik korozyon, sigorta akımı, kablo kesiti, dalga boyu.

Plan: hesaplar çekirdekte saf işlevler (`core/src/calc.*`, `kp_calc_*`), arayüz SwiftUI formları.
İlk dilim (S): **renk kodu, E serileri, direnç seri/paralel, regülatör (LM317 / ayarlanabilir), iz
genişliği, via, elektriksel aralık.** İkinci dilim (M): RF zayıflatıcı, kart sınıfları, kablo,
sigorta, dalga boyu, korozyon tablosu.

**Empedans hesabı** (Fatih istedi, 2026-12-01; ilk dilimin hemen arkasından): iletim hatları:
mikroşerit, stripline, topraklı eş düzlemli dalga kılavuzu, kenar kuplajlı diferansiyel
mikroşerit / stripline. İki yönlü: genişlik → Z0 (diferansiyelde Zdiff) ve hedef Z0 → genişlik.
Değerler karttan gelebilsin: `.kicad_pcb`'deki `(setup (stackup ...))` katman kalınlıkları ve
εr şu an yalnız kayıpsız saklanıyor, okunacak; seçili izin katmanı ve genişliğiyle empedansı
seçim bilgisinde göstermek de bu işe dahil. Formüller KiCad'in `pcb_calculator`'ının kullandığı
yayımlanmış modellerden (Hammerstad-Jensen, Kirschning-Jansen, Wheeler vb.) yeniden yazılır;
test vektörleri `pcb_calculator.exe`'den elle. **M**
Formüller standarttan ve KiCad kaynağından okunarak (davranış için) yeniden yazılır.

### 8. Çizim Sayfası Düzenleyici — okuma ve Sayfa Ayarları var (2026-12-23), düzenleyici yok

Var: projenin `.kicad_wks` dosyası (`.kicad_pro` → `page_layout_descr_file`) ya da KiCad'in varsayılanı
şemada ve PDF'te çiziliyor (`core/src/drawing_sheet.*`, oracle `wks_check.py`). "Sayfa ayarları" kâğıt
boyutunu ve anteti kayıpsız yazıyor (`core/src/page_settings.*`, oracle `page_check.py`).

Açık:
1. ~~`.kicad_wks` okuyucu + çizici~~ (resimler ve gömülü `kicad-embed://` sayfalar hariç).
2. ~~Sayfa Ayarları~~; projenin kullanacağı `.kicad_wks` dosyasını seçme yok. **S**
3. `.kicad_wks` düzenleyici (öğe ekle / taşı / sil, kaydet). **M**

### 9. Fabrika çıktıları (Eklenti ve İçerik Yöneticisi yerine) — var, genel biçimde

Var (`core/src/fab.*`, `kp_board_fab`, `kp_fab_zip`, uygulamada `makeFabrication`):
- Gerber X2, RS-274X, mm, 4.6, Ucamco 2023.08; dosya adları `<ad>-F_Cu.gbr` (KiCad adları, `.gbr`).
- Excellon: mm, ondalık, ayrı `<ad>-PTH.drl` ve `<ad>-NPTH.drl`, oval delikler G85 (KiCad'in
  "alternate" kipi), X2 dosya nitelikleri.
- BOM CSV: `"Reference","Value","Footprint","Qty","DNP"` + ek alanlar.
- Dizgi (CPL) CSV: `Ref,Val,Package,PosX,PosY,Rot,Side` (`top` / `bottom`), mm, DNP hariç.
- İş dosyası (gbrjob) ve hepsinin zip'i; kenar yoksa uyarı. Oracle: `fab_compare.py`, dizgi
  dosyası 305 elemanda KiCad'le aynı (README).

Eksik — üreticiye **doğrudan** yüklenebilir çıktı:
1. **Üretici ön ayarı** seçimi: "Genel (KiCad)", "JLCPCB", "PCBWay". Ön ayar dosya adlarını,
   uzantıları, BOM / CPL sütunlarını ve zip içeriğini belirler. **S**
2. **JLCPCB:** Protel uzantıları (`.GTL`, `.GBL`, `.GTO`, `.GTS`, `.GTP`, `.GKO`/`.GM1`, `.G1`…),
   BOM `Comment, Designator, Footprint, LCSC Part #` (Fabrication Toolkit'in başlığı; JLCPCB rehberi
   `LCSC PN` diyor, yükleme ekranı sütunu eşliyor) (aynı değer + footprint gruplanır, satır başına en
   çok 200 ref), CPL `Designator, Mid X, Mid Y, Rotation, Layer` (`Top`/`Bottom`, tek dosya, mm).
   LCSC numarası sembol / footprint alanından okunur (`LCSC`, `LCSC PN`, `LCSC Part #`,
   `JLCPCB Part #`). **S–M**
3. **Dönüş düzeltmesi:** KiCad footprint'inin sıfır yönü JLC kütüphanesindekinden bazı parçalarda
   farklı. Topluluk eklentilerinin kullandığı parça alanları okunur: `JLCPCB Rotation Offset`,
   `JLC Rotation Offset`, `FT Rotation Offset`, `Rotation Offset`, `RotOffset`
   (pozitif = saat yönünün tersine, derece) ve konum için `JLCPCB Position Offset`,
   `FT Position Offset`, `Position Offset`, `PosOffset` (`x,y` mm). Böylece bu eklentilerle
   hazırlanmış projeler aynen çalışır. Uygulama "JLC önizlemesinde yönü kontrol et" uyarısını
   gösterir. **Yapıldı.** Açık: KiKit'in `JLCPCB_CORRECTION` alanı (biçimi doğrulanmadı) ve paket
   adına göre kendi düzeltme tablomuz (eklentilerin tabloları kopyalanmaz). **S**
4. **Bayat bölge uyarısı:** kartta bölge varsa ve belge Netloom'da düzenlendiyse "bölge dolguları
   güncel değil, Gerber yanlış olabilir" uyarısı; üretimden önce DRC'yi çalıştırma önerisi (DRC
   zaten var). **S**
5. **PCBWay:** BOM `.xlsx`/`.csv` (bkz. 3. bölüm), centroid (konum dosyası) yalnız SMD parçalar, `Top`/`Bottom`, mm. **S**
6. **IPC-D-356 netlist** (isteğe bağlı, "gelişmiş"): iki üreticinin yükleme sayfası da istemiyor;
   JLCPCB'nin blogu elektrik testi için öneriyor. KiCad 10 `pcb export ipcd356` var. **S–M**
7. Şemadan BOM (alanlar şemada, karttaki footprint alanları eksik olabilir): şema açıksa BOM
   şemadan, değilse karttan. **S** Liste hazır (2026-12-23), fabrika paketi daha karttaki alanları kullanıyor.

## 3. Üreticilerin güncel dosya istekleri (web'den, 2026-11-29)

### JLCPCB

- **Gerber:** RS-274X, mm, 4.6; KiCad 9 rehberi "Protel uzantılarını kullan"ı açtırıyor.
  Gerekli katmanlar F.Cu, B.Cu, F.Mask, B.Mask, F.Silkscreen, B.Silkscreen, Edge.Cuts; SMT
  siparişinde F.Paste / B.Paste; iç katmanlar In1–In6.Cu yığın sırasıyla. Kenar yoksa sipariş
  bekletilebilir. [1][2]
- **Delik:** Excellon, mm, mutlak orijin, ondalık sayı biçimi; PTH ve NPTH ayrı
  (`<proje>-PTH.drl`, `<proje>-NPTH.drl`); oval delikler için "alternate" kip. [1][2]
- **Yükleme:** tek `.zip` ya da `.rar`; dosya adları İngilizce, özel karakter yok. [1]
- **BOM:** `.csv` / `.xls` / `.xlsx`; sütunlar `Comment`, `Designator`, `Footprint`, `LCSC PN`
  (LCSC numarası `Cxxxx`). Satır başına en çok 200 ref; tekrar eden ref olmaz. [3][4]
- **CPL:** `Designator`, `Mid X`, `Mid Y`, `Rotation`, `Layer`; mm; üst ve alt yüz tek dosyada,
  `T`/`B` ya da `Top`/`Bottom`. [3][4]
- **Eşleşme:** BOM ile CPL'deki ref'ler birebir aynı olmalı, büyük/küçük harf duyarlı ("R1" ≠ "r1");
  yalnız ikisinde de olan parçalar dizilir. [4]
- **Dönüş:** JLC'nin kütüphane yönü KiCad'inkinden bazı parçalarda farklı; topluluk eklentileri
  parça başına düzeltme alanı kullanıyor ve JLC önizlemesinde kontrol öneriyor. [6][7][8]

### PCBWay

- **Gerber:** RS-274X; en az bakır, serigrafi ve lehim pastası katmanları. [5]
- **BOM:** `.xls` / `.xlsx` / `.csv`; sütunlar: `Line#`, `Quantity Per Part Number`,
  `Reference Designator`, `Part Number`, `Part Description`, `Package`,
  `Type (Surface mount, Thru-hole or Hybrid)`; anahtar teslim siparişte ek olarak
  `Manufacturers Name`, `Manufacturers Part Number`, `Distributors Part Number`. [5]
- **Centroid:** Excel, `.txt` ya da `.pos`; ref, X, Y, açı, yüz (`Top`/`Bottom`); birim mm;
  yalnız SMD parçalar; yalnız delikli parçalı kartta gerekmez. [5][9]

### IPC-D-356

İki üreticinin yükleme sayfasında da yok. JLCPCB blogu elektrik testi için öneriyor. [10]
Öncelik düşük.

**Doğrulanmamış:** JLCPCB'nin BOM şablonundaki sütun başlığının son yazımı (`LCSC PN` mi,
`LCSC Part #` / `JLCPCB Part #` mı). Rehber `LCSC PN` diyor; yükleme ekranı sütunları elle
eşlemeye izin veriyor [4]. Kesinleştirmek için Fatih bir deneme kartını JLCPCB'nin teklif
ekranına yükleyebilir (sipariş vermeden). Bu dışa dönük bir adım, onu Fatih yapar.

## 4. KiCad 10 `kicad-cli` ile doğrulama (oracle)

Yerelde `C:\Program Files\KiCad\10.0\bin\kicad-cli.exe` (10.0.4). Komutların varlığı bu makinede
`--help` ile denetlendi. Grafik araçların (`pcb_calculator`, `bitmap2component`, `pl_editor`,
`gerbview`) CLI'si yok; onlar için aşağıdaki dolaylı yollar.

| Araç | Oracle |
|---|---|
| Fabrika çıktıları | `pcb export gerbers` (Protel'li ve `--no-protel-ext`), `pcb export drill` (Excellon, mm, mutlak, alternate oval, PTH/NPTH ayrı), `pcb export pos --format csv --units mm --side both`, `sch export bom --fields … --labels … --group-by Value,Footprint`, `pcb export ipcd356`. `fab_compare.py` genişletilir: Gerber çizimi piksel, delik listesi, CPL her ref için konum/açı (1 µm, 0,01°), BOM satırları küme olarak. JLCPCB / PCBWay sütun başlıkları 3. bölümdeki kaynaklara karşı ctest ile sabitlenir. |
| Gerber görüntüleyici | Var: `gerber_roundtrip.py`, `gerbv_corpus.py`. Eksik-katman denetimi için KiCad'den katman çıkarılmış setler. |
| Şematik düzenleyici | Var: `sch_edit_nets.py`, `sch_net_compare.py`, `sch_drag_sweep.py`. Yeni op'lar (tel, etiket, sembol yerleştirme) bu taramalara eklenir; ERC için `sch erc --format json` karşılaştırması; numaralama için düzenlenmiş dosyada `sch export netlist`. |
| Sembol düzenleyici | `sym upgrade` (KiCad dosyamızı açabiliyor mu), `sym export svg` ile önizlememiz piksel maskesi (`sch_compare.py` yöntemi); kayıpsızlık: KiCad 10 kütüphanesindeki her `.kicad_sym` açılıp değiştirmeden kaydedilince bayt bayt aynı. Pin / grafik op'ları sonrası `sym upgrade` + SVG. |
| Ayak izi düzenleyici | `fp upgrade`, `fp export svg`; pad karşılaştırması KiCad'in python.exe'si + pcbnew ile (`place_check.py` yöntemi, 1 nm); kayıpsızlık KiCad 10 `.pretty` kütüphanelerinin hepsinde. |
| PCB (bölge doldurma) | `pcb drc --refill-zones --format json` ve pcbnew `ZONE_FILLER` ile doldurulmuş alanlar; bizim dolgularla alan / XOR farkı (% eşik), kısa devre yok. |
| Çizim sayfası | `sch export svg --drawing-sheet <dosya.kicad_wks>` ve `pcb export svg --drawing-sheet`; bizim çizimle piksel maskesi. Yazdığımız `.kicad_wks` dosyası KiCad'e verilir; çıktı varsayılan sayfadan farklıysa KiCad dosyayı okuyabilmiştir. |
| Resim dönüştürücü | CLI yok. Ürettiğimiz `.kicad_mod` / `.kicad_sym` → `fp export svg` / `sym export svg` → raster; eşiklenmiş kaynak resimle örtüşme (IoU ≥ 0,99). Birkaç logo `bitmap2component.exe` ile elle karşılaştırılır. |
| Hesap araçları | CLI yok. `calc_check.py`: aynı standartlardan bağımsız ikinci hesap, rastgele girdiler; ctest `calc_tools` (`samples/calc/tools.txt`). |

## 5. Öneri sırası

Önce iki ön koşul: **Faz 9'un commit'i** (sembol ve ayak izi düzenleyici `fpgen` / `symgen` /
`sexpr_out.h` üzerine kurulacak) ve Eagle dalının durumu. İkisi de Fatih'in onayını bekliyor.

1. **Fabrika çıktıları (9)**: üretici ön ayarları, JLCPCB / PCBWay BOM + CPL, dönüş düzeltmesi,
   bayat bölge uyarısı. Fatih'in açıkça istediği şey bu; altyapı hazır. **S–M**
2. **Hesap Araçları (7), ilk dilim**: bağımsız, hızlı, risksiz. **S** Arkasından **empedans
   hesabı** (Fatih istedi, 2026-12-01; stackup okuma dahil). **M**
3. **Şematik Düzenleyici (1)**: tel / etiket çizme (çekirdek hazır), sembol tarayıcı + yerleştirme,
   numaralama, şemadan BOM. Şemadan karta tam akış için şart. **M–L**
4. **Ayak İzi (4) ve Sembol Düzenleyici (2)**: Faz 9 commit'inden sonra; önce açma / kayıpsız
   kaydetme, sonra düzenleme op'ları. **L + L**
5. **PCB eksikleri (3)**: flip, grafik / metin, **seçilen yolun uzunluğunu ayarlama** (Fatih
   istedi, 2026-12-01), sonra bölge doldurma. **L**
6. **Çizim Sayfası (8)**: okuyucu + çizici, Sayfa Ayarları, sonra düzenleyici. **M**
7. **Resim Dönüştürücü (6)**. **M**
8. **Gerber Görüntüleyici (5)** küçük eklemeleri ve Hesap Araçları ikinci dilim. **S + M**

Ortak kurallar: her araç ücretsiz; yeni arayüz metinleri `ui.tsv` / `core.tsv`'ye 11 dilde; her
yeni ekran için CI'de `shoot` satırı; Netloom'un satış sitesine bağlantı yok (3.1.1). Üretici
sitelerine bağlantı fiziksel ürün olduğu için 3.1.1 kapsamında görünmüyor (3.1.3(e)), ama ilk
sürümde bağlantı koymadan, yalnız "zip'i üreticinin sitesine yükle" metniyle başlamak en güvenlisi.

### Hafta planından sonraki sıra (Fatih'in kararı, 2026-12-23)

1. **Sağlamlık:** iPhone, iPad ve Android'de her ekran gerçek dokunuşla denenir (`UITests`, `touch.yml`);
   uygulama kapansa da kaydedilmemiş iş kaybolmaz. Android'de 88 MB'lık kart (Jetson) kaydedilebiliyor
   (256 MB'lık yığında; 2026-12-23). Kalan: çok büyük kartta 3B akıcılığı. Jetson'da yük parçalarda değil,
   kart yüzünde: yüz başına 0,8–1 milyon üçgen, bütün parçalar 0,25 milyon (`kpcli render3d` `faces=`);
   TECNO Spark 20C'de 15 kare/s. Üçgenler görüntü değişmeden yarıya indi (2026-12-23: 1.007.667 → 514.181;
   çizginin ek yerlerinde üst üste binen yarım daireler kalktı, ctest `stroke_shapes`). PC'de (RTX 4070
   Laptop, OpenGL, 720 × 1400, 4x MSAA) yüzün çizimi 0,26 → 0,20 ms; telefondaki kazanç daha ölçülmedi.
   Yetmezse: uzaktan bakınca yuvarlak uçları kaba çizmek.
   **"Yeni proje"** (2026-12-23; Fatih: "yeni proje diyip önce şematik sonra pcb çizmesi gerekmiyor mu"): başlangıç
   ekranındaki "Yeni kart"ın yerine geçti. Yalnız ad sorulur, proje şema ve kartla birlikte doğar (`new_project.*`,
   `kp_project_new`), boş şema düzenlemede açılır; katman sayısı ve kart ölçüsü ilk "Kartı şemadan güncelle"de sorulur.
   Bu yol baştan sona yürünürken bulunan kusurlar düzeltildi: yeni sembol ve karta gelen yeni parçalar üst üste
   konuyordu, footprint'i olmayan parçada "kart güncel" yazıyordu, klavye pencerenin düğmelerini ekranın dışına
   itiyordu (Android). Aynı yolu iPhone, iPad (`testNewProject`) ve Android (`taps.py` `new_project`) testleri yürür:
   ad, iki parça, footprint'leri, tel, kart, üretim dosyaları.
2. **0.11.0 sürümü:** GitHub'ın ürettiği IPA'da da tam 3B model paketi. Hatalı sürüm yüklenmez: 1 bitmeden
   sürüm çıkmaz. Anten hesabı adım sınırında yarım kalırsa sonuçla birlikte uyarı çıkar (`settled`),
   kararsızlaşırsa sonuç yerine hata verir (2026-12-23, ctest `antenna_unfinished`).
3. **Tek dosyalı proje (`.netloom`):** KiCad dosyaları değişmeden bir ZIP'in içinde; dosya düzeni bozulamaz.
4. **KiCad eksikleri (kesin):** ~~seçilen yolun uzunluğunu ayarlama~~ (2026-12-23), ~~şemadan BOM~~ (2026-12-23), ~~alt sayfa ve veriyolu~~ (2026-12-23),
   ~~çizim sayfası ve sayfa ayarları~~ (2026-12-23), ~~hesap araçları~~ (2026-12-23), ~~resimden serigrafiye~~ (2026-12-23).
5. **İlk denemeler:** ngspice ile devre benzetimi; akım ve gerilim düşümü haritası; sonra filtreler ve
   antenin kalanı. (ngspice kaynağını indirmeden önce Fatih'e sorulur.)
   **Anten hesabı ekran kartında** (Fatih istedi, 2026-12-22): iPad'de Metal, Android'de karşılığı. `ems`
   yalnız işlemcide çalışır; zaman adımı, PML, bakır kaybı, besleme ve uzak alan toplamı bizim yazacağımız
   kısım. Ölçü işlemcideki sonuç: aynı model iki yolda aynı çıkmalı. Sade deneme (PML'siz, RTX 4070 Laptop):
   0,41 M hücrede 10.100, 3,25 M hücrede 2.100 Mhücre/s; işlemci 541–773. Tablette ölçülmedi, ilk iş o.

App Store ve HarmonyOS şimdilik beklemede.

### Uygulama hazır olduktan sonraki büyük işler (Fatih'in kararları, 2026-12-22)

Önce hafta planı ve uygulamanın yayına hazır olması; aşağıdakilere ondan önce başlanmaz. İstisna:
**anten tasarımı** 2026-12-23'te Fatih'in isteğiyle hafta planına 7. adım olarak girdi (sembol ve
ayak izi düzenleyicisinden sonra).

1. **Devre benzetimi — kesin yapılacak, ilk sırada.** KiCad'in Simulator'ı; bu belgenin ilk hâlinde
   unutulmuştu. KiCad'de olduğu için ücretsiz çekirdekte kalır.
   - Motor: ngspice (KiCad de onu kitaplık olarak kullanır). Lisansı "Modified BSD", gömülebilir;
     başka lisanslı parçaları var (Debian'ın dökümüne göre `frontend/numparam` LGPL,
     `spicelib/devices/adms` GPL): GPL olanlar derlemeye alınmaz, LGPL olanlar için yükümlülük ya da
     yerine kendi kodumuz ayrıca kararlaştırılır.
   - İlk adım bir risk denemesi: ngspice'ı iOS ve Android için statik derleyip bir RC devresi
     çözdürmek (iPad'de ayrı süreç yok, motor uygulamanın içinde çalışmalı ve durdurulabilmeli).
     Kaynağı indirmek için Fatih'e sorulur.
   - Sonra: şemadan SPICE netlisti (`Sim.*` alanları, `kicad-cli sch export netlist --format spice`
     oracle), model atama, geçici rejim / AC / DC tarama, dokunmatik osiloskop ekranı, değeri
     parmakla değiştirip yeniden çalıştırma.
2. **Akım yoğunluğu ve gerilim düşümü haritası.** **İlk sürümü yapıldı** (2026-12-23): `core/src/copper_flow.*`,
   `kpcli flow KART NET from=P1.1 to=C1.2:1 [png=... what=drop|density]`. Pistler, padler, dolgular ve vialar; kare
   ızgara + çok ızgaralı eşlenik gradyan, tamamı kendi kodumuz. KiCad'in bakırı üstünde bağımsız sonlu eleman hesabıyla
   86/86 uyuştu. Uygulamalarda (`App/VoltageDropViews.swift`, `core/VoltageDrop.kt`, `ui/VoltageDropViews.kt`): net,
   akımın geldiği ve gittiği padler listeden, sıcaklık; sonuç kartın üstünde renkli harita (düşüm ya da akım yoğunluğu,
   katman katman). Kalan: padleri karta dokunarak seçme, dönüş yolu (GND) ile birlikte hesap, seri parçalar. Bulunan açık kaynak örnek padne (KiCad'e yönelik, Python) GPL-3.0: gömülmez,
   kodu kopyalanmaz, sonuç karşılaştırması için çalıştırılabilir. Fatih'in bildiği başka bir yazılım
   var, adını söyleyecek.
3. **RF: anten ve filtre tasarımı** (anten: hafta planının 7. adımı). Alan çözücü: KarpelesLab'in `ems`
   kitaplığı (MIT, saf Rust); openEMS (GPL) yalnız karşılaştırma için. 2026-12-22 denemesi: yama anten,
   saplama ve alçak geçiren filtrede iki program aynı sonucu verdi, `ems` 2,5–3,3 kat hızlı.
   **Anten ilk sürümü yapıldı** (2026-12-23, `phase-library-editors`): yama, ters F, tek kutup; formülle ilk boyut,
   alan hesabı, frekansa ayarlama, S11 ve ışıma eğrileri, footprint (`core/src/antenna.*`, `core/em/`). openEMS'e
   karşı fark ters F'te %1, tek kutupta %2–3. Açık: başka anten türleri, kartın kendi bakırı ve kutusuyla hesap, filtre.

Yapılmayacak: şemadaki işlemcide kod çalıştırma (Arduino / Pico; Fatih: "çok riskli"), kamerayla
kartın üstüne bindirme (Fatih: "gerek yok").

## 6. Kaynaklar

1. JLCPCB, "How to generate Gerber and Drill files in KiCad 9":
   https://jlcpcb.com/help/article/how-to-generate-gerber-and-drill-files-in-kicad-9
2. JLCPCB, "How to generate Gerber and Drill files in KiCad 7" (delik ayarları):
   https://jlcpcb.com/help/article/how-to-generate-gerber-and-drill-files-in-kicad-7
3. JLCPCB, "How to generate BOM and Centroid files from KiCad 8":
   https://jlcpcb.com/help/article/how-to-generate-bom-and-centroid-files-from-kicad-8
4. JLCPCB, "Advice for BOM and CPL files preparation":
   https://jlcpcb.com/help/article/advice-for-bom-and-cpl-files-preparation
5. PCBWay, "Assembly file requirements": https://www.pcbway.com/assembly-file-requirements.html
6. bennymeg, JLC Plugin for KiCad (dönüş / konum düzeltme alanları):
   https://github.com/bennymeg/JLC-Plugin-for-KiCad
7. bennymeg, Fabrication Toolkit (`FT Rotation Offset` vb.): https://github.com/bennymeg/Fabrication-Toolkit
8. KiKit, "Fabrication: JLC PCB" (`JLCPCB_CORRECTION`): https://yaqwsx.github.io/KiKit/latest/fabrication/jlcpcb/
9. PCBWay, "What files are requested for assembly production":
   https://www.pcbway.com/helpcenter/pcb_assembly_ordering/What_files_are_requested_for_assembly_production_.html
10. JLCPCB blog, "Why a Clean PCB Netlist Is the Foundation of Successful Manufacturing":
    https://jlcpcb.com/blog/clean-pcb-netlist-foundation
