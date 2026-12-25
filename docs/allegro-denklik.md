# Allegro'ya denklik — yüksek hızlı kart tasarımı

Fatih'in isteği (2026-12-08): "Allegro'dan bir farkı kalmasın, ona denk yapalım." Ardından netleştirdi:
3B görünüm ve bakır dolgu her kart programında **zaten olması gereken** şeyler. Allegro'dan
beklenen asıl şey **yüksek hızlı kart tasarımı**. Karşılaştırılan ürün Cadence **Allegro X PCB
Designer**'ın yüksek hız tarafı: kısıt yöneticisi, empedans, diferansiyel çiftler, gecikme
eşleme, yüksek hız yönlendirme ve tasarım sırasında analiz.

## 1. İlkeler

- **Ana yol yüksek hız (YH0–YH5).** Temel eksikler (bölüm 4) ayrı yürür; yalnız yüksek hızın ön
  koşulu olanlar (bakır dolgu, itmeli yönlendirici) sıraya bağlanır.
- **Dosya biçimi KiCad olarak kalır.** Katman yapısı `stackup`, net sınıfları `.kicad_pro`, özel
  kurallar `.kicad_dru`, ayar desenleri `tuning_pattern`; KiCad'de yeri olmayan bilgi (ör. malzeme
  kütüphanesi, arayüz şablonu adı) proje klasöründe ayrı bir Netloom dosyasında, KiCad dosyası
  bozulmadan.
- **Doğrulama:** KiCad 10'da karşılığı olanlar (diferansiyel çift ve uzunluk/kayma kuralları,
  menderes, net sınıfları) KiCad'e karşı oracle'la. Karşılığı olmayanlar (empedans, gecikme,
  karışma, dönüş yolu) yayımlanmış formüllere, standartlara (IPC-2141, IPC-2221/2152) ve bilinen
  ölçüm/benzetim sonuçlarına karşı test vektörleriyle. Allegro ticari bir ürün ve elimizde yok;
  kodu ve belgeleri kopyalanmaz, yalnız ne yaptığı referans alınır.
- iPad'de anında sonuç: önce formül ve geometri; ağır benzetim (S-parametresi, göz diyagramı) en sona.

## 2. Yüksek hız: Allegro'da olan, Netloom'da olan

| Yetenek | Allegro | Netloom bugün |
|---|---|---|
| Katman yapısı düzenleyici, malzeme kütüphanesi (Dk/Df, frekansa göre) | Var | Stackup okunuyor (yoksa KiCad'in varsayılanı), düzenleyici yok |
| Empedans: hedef Z0 / Zdiff'ten katmana göre genişlik ve aralık | Var (alan çözücü) | Kapalı formül, 4 hat türü, iki yönlü (YH0) |
| Empedans güdümlü net sınıfları ve kurallar | Var | `.kicad_pro` genişlik/aralık okunuyor, düzenleme yok |
| Diferansiyel çift tanıma, aralık toleransı, bağlanmamış uzunluk, faz/kayma | Var | Var (denetim KiCad 10 ile aynı; kayma çiftin iki neti arasında, fazın yol boyunca denetimi yok) |
| Diferansiyel çift yönlendirme (aralığı koruyarak, ortak via) | Var | Var: kalemle iki iz birlikte; pistin ortasından başlamaz |
| Uzunluk ve gecikme (ps) kuralları, katmana göre yayılma hızı, via ve pad-to-die dahil | Var | Uzunluk, kayma ve via sayısı kuralları var, net sınıfına göre uygulamadan yazılır; ps birimi yok |
| Eşleşmiş gruplar (toleranslı), Xnet (seri dirençten geçen net), pin çiftleri | Var | Net sınıfı grup olarak (kayma kuralı); Xnet ve pin çifti yok |
| Canlı zamanlama göstergesi (hangi net kısa/uzun, renkli) | Var | Yok |
| Otomatik-etkileşimli gecikme / faz ayarı (menderes) | Var | Var: tek iz, çiftin kısa izi, çiftin tamamı (KiCad'in `tuning_pattern` biçimi) |
| Topoloji: zincir, fly-by (DDR), T dalı | Var | Yok |
| Via sayısı, saplama (stub) uzunluğu, backdrill, dış katmanda açık uzunluk sınırı | Var | Via türleri okunuyor; kural yok |
| Paralellik / karışma (crosstalk) kuralları | Var | Yok |
| Tasarım sırasında analiz: segment empedansı, kuplaj, dönüş yolu, yansıma | Var | Yok |
| Arayüz kısıt şablonları (DDR, PCIe, USB vb.) | Kurulabilir (ECSet) | Yok |

## 3. Aşamalar

Her aşama bir sürüm; oracle'lı test, 11 dil, CI ekran görüntüsü.

1. **YH0 — Katman yapısı ve empedans** (Fatih'in seçtiği empedans işi burada)
   - Stackup okuma/düzenleme: katman kalınlıkları, bakır kalınlığı, Dk/Df; küçük malzeme kütüphanesi
     (FR-4 sınıfları, yaygın yüksek hız laminatları, değerler üretici veri sayfalarından).
   - Empedans hesabı: mikroşerit, gömülü mikroşerit, stripline (simetrik/asimetrik), topraklı eş
     düzlemli; kenar kuplajlı diferansiyel mikroşerit/stripline. İki yönlü (genişlik → Z0, hedef
     → genişlik/aralık). Seçili izin empedansı seçim bilgisinde.
   - Net sınıfı ekranı: hedef empedans → katman başına genişlik/aralık önerisi, `.kicad_pro`'ya yazma.
   - `.kicad_dru` okuma ve DRC'de uygulama (KiCad'e karşı oracle) — boyut kuralları yapıldı.

   **Durum (2026-12-09, dal `phase-yh0`):**
   - Yapıldı: `core/src/stackup.*`: KiCad'in stackup'ı, dosyada yoksa KiCad'in varsayılan yığını;
     bakır katman başına iz geometrisi (dış katman mikroşerit, iç katman stripline; düzlemler komşu
     bakır katmanlar, iç katmanda εr iki yanın kalınlık ağırlıklı ortalaması). `core/src/impedance.*`:
     mikroşerit (Hammerstad-Jensen + Kirschning-Jansen dağılımı), stripline (Cohn / Wheeler; kaydırılmış
     iz iki ortalı hattın paraleli), kuplajlı mikroşerit (Kirschning-Jansen 1984), kuplajlı stripline
     (Cohn 1955, ortalı ya da kaydırılmış); hedef empedanstan genişlik. Uygulamada empedans sayfası
     (`App/ImpedanceViews.swift`; kart katmanı seçilince değerler stackup'tan gelir), `kpcli zcalc`,
     `zcheck`, `stackup`.
   - Doğrulama: mikroşerit, stripline ve kuplajlı mikroşerit KiCad 10'un hesaplayıcısıyla 926 durumda
     aynı (Z0 ve εeff %0,000; Zdiff %0,26: KiCad statik Zo'nun iki katını yazıyor, biz frekanstakini,
     KiCad'in kendi sentezi gibi) — `samples/calc/impedance_kicad10.txt`. KiCad'in transline kodu yalnız
     uygulama dışında oracle olarak derlendi (Fatih'in onayıyla), Netloom'a kod girmedi. Stackup okuma
     19 kartta pcbnew + IPC-2581 ile aynı (`tools/oracle/stackup_compare.py`). Kuplajlı stripline için
     KiCad güvenilir değil (aşağıda); 2B alan çözücüye (`tools/oracle/fd_stripline.py`) karşı Zdiff
     ≤ %2,9, çift mod ≤ %3,7, tek kaydırılmış iz ≤ %3,1 (KiCad'in de modeli) — ctest `stripline_field`.
   - KiCad 10'da bulunanlar (KiCad'e bildirilebilir): kuplajlı stripline eliptik integrale k yerine
     m = k² bekleyen yordama k veriyor (w/b = 2 havada tek iz sınırı 36,15 Ω, kendi stripline'ı 38,58);
     Cohn'un yakın aralık tek mod formülünde √εr eksik (tek mod %17'ye kadar sapıyor); IPC-2581
     dışa aktarımı her alt katmana ilk alt katmanın kalınlığını/malzemesini yazıyor; pcbnew malzemesi
     boş maske/alt katmanın εr/tanδ'sını kaydetmiyor; birim yayılma gecikmesinde c = 2,99e8.
   - **2B alan çözücü (2026-12-10):** `core/src/field_solver.*`: dereceli ızgara, sonlu hacim, PCG,
     üç iç içe ızgarada Richardson; Z0 = η0/√(C·C0). Masaüstünde hat başına ~0,25 s, genişlik birkaç
     çözüm. Kapalı formu iyi olmayan hatlar için: eş düzlemli dalga kılavuzu (CPW, CPWG) ve kaplamalı
     mikroşerit (lehim maskesi; kaplama εr = alttaş εr ise gömülü mikroşerit). CPW/CPWG'nin bilinen
     kapalı formları (konformal dönüşüm + Gupta kalınlık düzeltmesi) PCB bakırında %4–10 sapıyordu,
     bu yüzden uygulamada yalnız alan çözücü. Kaplamalı mikroşeridin kapalı formu da var (Bahl'ın gömülü
     mikroşeridi, kaplama alttaş yüzeyinden ölçülür; farklı εr'li kaplama için kendi genellememiz):
     alan çözücüye göre Z0 ≤ %3,1. Doğrulama `samples/calc/line_field.txt`: kesin ince şerit sınırları
     (havada ve dielektrik yarı uzayda CPW, havada mikroşerit: Hammerstad-Jensen'in hava formülü) ve
     aynı yöntemin Python sürümü (`tools/oracle/fd_line.py`, 4 kat ince ızgara). İnce şerit sınırında
     %0,2–0,3 düşük okuyor (bıçak kenarı tekilliği yavaş yakınsar); kalın bakırda Python'a göre ≤ %0,1.
     ctest `line_field` (%0,5) ve `covered_microstrip` (%3,5).
   - Bulgu: Hammerstad-Jensen'in kalınlık düzeltmesi (KiCad 10 da aynı) kalın bakırda (t/h 0,09–0,35)
     alan çözücüye göre Z0'ı %1,5–2,4 yüksek, εeff'i %3–4,9 düşük veriyor; ince şeritte fark ≤ %0,22.
     Mikroşerit modeli KiCad'le aynı kalsın diye değiştirilmedi; kaplamalı hatlar alan çözücüyle.
   - Uygulama: empedans sayfasında "Kaplamalı mikroşerit", "Topraklı eş düzlemli dalga kılavuzu",
     "Eş düzlemli dalga kılavuzu" (alan çözücü arka planda; dış katmanda kaplama stackup'taki lehim
     maskesinden). CI ekran görüntüsü 40.
   - Seçili iz (2026-12-10): seçim bilgisinde izin / yay izin empedansı ve parçanın gecikmesi
     (katmanın stackup geometrisi, empedans sayfasının kapalı formları, 1 GHz; dış katmanda maskesiz
     mikroşerit, KiCad'in hesaplayıcısı gibi). ctest `track_impedance`.
   - Net sınıfı hedef empedans (2026-12-10): her sınıfa Z0 / Zdiff + aralık + tolerans; Netloom bunları
     projenin `.kicad_dru` dosyasına katman başına genişlik kuralı olarak yazar (`impedance_rules.*`,
     `kp_zrules_*`, `kpcli zrules`). min/maks = hedefin ±toleransındaki empedansın genişliği; çift
     kuralı `A.inDiffPair('*')` ile ve `diff_pair_gap`. Blok işaretler arasında, dosyanın **sonunda**
     (KiCad 10'da aynı nesneye uyan son kural kazanır: oracle'da doğrulandı); hedefler dosyadaki
     `# netloom-impedance` satırlarından geri okunur, hepsi kaldırılınca kullanıcının dosyası bayt bayt
     geri gelir, dosyanın satır sonu korunur, `'`/`"` içeren sınıf adları atlanır.
     Oracle `tools/oracle/zrules_check.py` (KiCad 10 DRC): pic_programmer'da 4 net / 165 iz, sentetik
     4 katmanlı kartta mikroşerit + stripline + çift, 9 hedefte KiCad'in `track_width` ihlalleri =
     Netloom'un [min, maks] dışında saydığı izler, 0 fark (KiCad ihlal türü başına en çok 199 bildirir;
     sentetik kart 180 iz). ctest `zrules_write`, `zrules_remove`. Uygulama: empedans sayfasından "Net
     sınıfı empedansı" (proje klasöründen açıldıysa `.kicad_dru`'ya kaydeder, tek dosyada dışa aktarır).
     CI ekran görüntüsü 41.
   - Stackup düzenleyici (2026-12-10): bakır / dielektrik (alt katman başına) / lehim maskesi kalınlığı,
     malzeme, εr, tanδ ve bakır yüzey kaplaması tek geri-al adımında (`SetStackup`, `kp_edit_set_stackup`,
     `kpcli stackupedit`). Dosyadaki `(stackup ...)` yerinde yamalanır (tek satırlı katmanlar,
     `addsublayer`, `locked` korunur; dosyanın geri kalanı bayt bayt aynı); stackup'ı olmayan karta
     KiCad'in varsayılan yığını değişikliklerle KiCad 10 biçiminde yazılır; `(general (thickness))`
     yığın toplamını izler (KiCad'in penceresi gibi). KiCad malzemesiz katmanın εr/tanδ'sini kaydederken
     attığı için yalnız εr/tanδ verilen katmana malzeme "Custom" yazılır. Malzeme kütüphanesi
     (`materials.cpp`): Rogers RO4350B / RO4003C (tasarım Dk, Df 10 GHz), Isola FR408HR / 370HR (1 GHz),
     JLCPCB 7628 / 3313 / 2116 / 1080 (Df yayımlanmamış), FR4 ve maske (KiCad varsayılanı).
     Oracle `tools/oracle/stackup_edit_check.py` (KiCad 10, pcbnew yükle+kaydet + IPC-2581): 6 kart
     (alt katmanlı, stackup'sız, 4 katmanlı dahil), değerler KiCad'de aynı okunuyor, istenen değerler
     yerinde, kart kalınlığı = toplam, dosyanın geri kalanı değişmemiş, KiCad'de kaydedince değerler
     korunuyor: 6/6. ctest `stackup_edit_sublayers`, `stackup_edit_default`, `stackup_edit_reject`.
     Uygulama: empedans sayfasında "Katman yığınını düzenle"; CI ekran görüntüsü 42.
   - `.kicad_dru` Netloom DRC'sinde (2026-12-10): `custom_rules.*` kendi okuyucusuyla (KiCad kodu yok)
     `track_width`, `via_diameter`, `hole_size` (min / maks), `(layer ...)` (ad, `outer`, `inner`),
     `(severity ...)` ve tek öğe koşullarını (`A.NetClass`, `A.NetName`, `A.Type`, `A.Layer` ==/!= joker
     karakterli ve büyük-küçük harf duyarsız; `A.inDiffPair('...')`, `A.isPlated()`, `&& || !`, parantez)
     uygular. KiCad 10'da ölçülen birleştirme kuralı: uyan kurallardan dosyada en sonda olanı ihlali
     adlandırır ve önemini verir; onun vermediği min / maks önceki uyan kurallardan, hiçbiri min
     vermezse kart ayarından gelir (o zaman ihlal "kart ayarları"nındır). Uygulanamayan kurallar
     (B. koşulları, diğer kısıtlar, bilinmeyen özellikler) tahmin edilmez, DRC notunda adıyla listelenir.
     `kp_board_drc_rules`, `kpcli drc --dru | --no-dru` (yoksa kartın yanındaki dosya). Oracle
     `tools/oracle/dru_drc_check.py`: 34 durum (sentetik 4 katmanlı kart: 6 genişlikte izler, yaylar,
     çiftler, kör ve mikro via; pic_programmer: kaplamalı / kaplamasız delikler; ecc83-pp), her ihlal
     öğe, önem, kural adı, sınır ve değerle KiCad 10'unkiyle aynı: 34/34. ctest `dru_drc`, `dru_drc_rule`
     (`samples/calc/dru`). Uygulama: DRC kartın yanındaki `.kicad_dru`'yu (ya da içe aktarılanı)
     kullanır, panelde dosya adı; net sınıfı empedans kuralları kaydedilince DRC yeniden çalışır.
   - Kalan (sonraki aşamalara): `clearance`, `length`, `skew` gibi kısıtlar ve B. koşulları
     (YH1–YH2 ile birlikte; `diff_pair_gap` ve `diff_pair_uncoupled` YH1'de geldi).
2. **YH1 — Diferansiyel çiftler**
   - Tanıma (`_P/_N`, `+/-`, `P/N`), çift kuralları; DRC: aralık, bağlanmamış uzunluk, kayma.
   - Pencil ile çift yönlendirme: aralık korunur, ortak via deseni, çifti birlikte taşıma.
   - Ön koşul: itmeli yönlendiricinin temeli (izler birbirini itmeden çift çizmek pratik değil).
   - **Çift DRC'si** (2026-12-11, dal `phase-yh1`): `drc_diff_pair.*`, kendi kodumuz (KiCad kodu yok).
     KiCad 10'un çift tanıması (sondaki rakam ve `_` atlanır, sonra `+`/`P` ↔ `-`/`N`; eşi kartta
     olmalı); net sınıfının çift aralığı (sınıfta yoksa Default'unki, en az kart açıklığı) ve `.kicad_dru`
     `diff_pair_gap` (min / maks) ile `diff_pair_uncoupled` (maks), iki öğeli koşullar iki yönlü
     (`A.inDiffPair(...)` vb.). Kuplaj KiCad'in tamsayı nm geometrisiyle: aynı katmanda paralel düz
     parçalar (doğruları KiCad'in 32 bit aralığı dışında kesişenler de paralel sayılır) ve eş merkezli
     yaylar (yay merkezi KiCad'in yöntemiyle: kirişlerin eğiminden, noktaların ±0,5 nm yuvarlamasının
     belirsizliğiyle; 100 / 10 nm ızgara noktası bu belirsizlik içindeyse o), ortak izdüşüm, en yakın noktalar
     arasında başka bakır varsa kuplaj yok. Bağlanmamış uzunluk = uzun netin pist uzunluğu − kuplajlı
     uzunluk. KiCad'in uzunluk ayarlama desenlerinin (`(generated (type tuning_pattern))`) izleri
     kuplajdan ve uzunluklardan çıkarılır (KiCad gibi). Çift aralığı sınıf açıklığından küçükse çiftin
     iki neti arasındaki açıklık çift aralığıdır (KiCad'in örtük kuralı). Kodlar
     `diff_pair_gap_out_of_range`, `diff_pair_uncoupled_length_too_long` (KiCad 10 gibi varsayılan hata);
     aralık ihlali yalnız kısıtı olmayan ya da bağlanmamış uzunluğu aşan çiftlerde, KiCad gibi.
     Seçim bilgisinde pist / yay / via için çiftin eşi.
   - Oracle `tools/oracle/dp_drc_check.py` (KiCad 10 DRC, KiCad'in python.exe'siyle): sentetik kartta
     16 çift (basamak, araya giren bakır, eksen ve 45° yaylar, via, kendi pad'inden çıkan, ters yönlü,
     eş doğrusal, açılı, kısmi örtüşme) ve 15 kural durumu (yalnız sınıf, kural katmanı, net adı koşulu,
     min / maks birleştirme, uyarı, yok sayma, kart açıklığı, sınıfta aralık yok, açıklık); her ihlal
     önem, kural adı, konum, sınır ve değerle, ayrıca çiftin iki neti arasındaki açıklık ihlalleri: 15/15
     aynı. `--demos`: KiCad'in çiftli 10 demo kartı kendi proje ve kural dosyalarıyla: hepsi aynı
     (vme-wren 22 ihlal, diğerlerinin kuralları ihlal üretmiyor). `--demos --tight` aynı kartlara sıkı
     bir çift kuralı koyar (aralık 0,30–0,31 mm, bağlanmamış ≤ 0,5 mm) ki gerçek kartlardaki her çiftin
     kuplajı karşılaştırılsın: 3189 ihlal (Jetson AGX Thor 2268, vme-wren 618, CM5 186, StickHub 73,
     One-Air-Max 20, RoyalBlue54L 14, tinytapeout 10), hepsi KiCad 10'unkiyle aynı. Gerçek kartlar
     üç hata yakalattı: uzunluk desenlerinin izleri, KiCad'in 32 bit aralığı dışında kesişen doğruları
     paralel sayması ve yay merkezinin ızgaraya oturtulma koşulu. KiCad aynı kuplajı bazen iki kez
     bildirir (ikinci kural adıyla) ve iki kuplaj aynı konum ve değeri paylaşabilir: aralık ihlalleri küme olarak, konumda
     1 µm toleransla karşılaştırılır. RoyalBlue54L demosunun her `teardrops` bloğunda
     `(curved_edges no)filter_ratio 0.9)` var (`(` eksik); KiCad o çocuğun `(`'ını isteğe bağlı okur,
     Netloom da artık öyle (2026-12-13; kendi kurallarıyla 0, sıkı kuralla 14 ihlal, aynı). ctest
     `dp_drc`, `dp_drc_arc`, `dp_clearance`, `dp_pick` (`samples/calc/dp`, `--fixture` ile üretilir).
   - **İtmeli yönlendiricinin temeli** (2026-12-13, dal `phase-yh1-route`): `shove.*`, kendi kodumuz
     (KiCad'in PNS kavramlarından esinli davranış, kod yok). Kalem rotası başka netin pistine çarpınca
     o pist yana itilir: "çizgi" = aynı net / genişlik / katmanda, iç eklemlerinde tam iki parça
     birleşen, pad / via / yay ucu olmayan zincir; uçları yerinde kalır. Çizgi, iten bakırın (rota
     parçaları ve via'ları, sonra itilen çizgiler) sekizgen zarfının (yarıçap + açıklık + yarı genişlik)
     etrafından iki yönde yürütülür; her aday zarfa yakın, kısa 45° yollarla toplanır, mikro
     basamaklar katlanır, nm'ye oturtulur. Geçerli aday: uçlar aynı, kendini kesmiyor, sabit bakıra
     (pad, via, yay, grafik) açıklığı koruyor, önceden var olan yakınlıklar kötüleşmiyor, kendi
     netinden dokunduğu bakıra dokunmaya devam ediyor; en az çarpışan, sonra en kısa aday seçilir.
     İtilen çizgi sıradakini iter (en çok 48 çizgi). İtilmez: pad, via, yay pist, kilitli pist,
     uzunluk deseni, rotayı kesen çizgi, ucu zarfın içinde kalan çizgi; o zaman rota eskisi gibi
     çakışmayı işaretler ve nedenini söyler. Kayıt tek geri al adımı. Uygulamada çizim çubuğunda ↔
     düğmesi (varsayılan açık), itilen pistler önizlemede turuncu.
     Oracle `tools/oracle/shove_check.py` (KiCad 10 DRC'si, bölgeler yeniden doldurularak): sentetik
     12 durum (paralel, 3'lü zincir, kısa, 45°, köşe, başka katman; itilmemesi gereken 6 durum) 12/12;
     `--demos --per 12`: pic_programmer, video, kit-dev-coldfire, StickHub, interf_u kartlarında
     pad'den pad'e bir çizgi silinip yana kaydırılmış bir kalem çizgisiyle yeniden çizilir: 58 rota,
     51 kaydedildi (7'sinde başka çizgiler itildi), 7 reddedildi, hiçbirinde yeni ihlal ya da kopukluk
     yok (yönlendiricinin kendi "çok yakın" uyarısı verdiği 15 rota kendi netindeki yakınlık için
     muaf). ctest `shove_cascade` (3 çizgi itilir, geri al bayt bayt), `shove_refused`.
     Açıklık, pist genişliği ve via net sınıfından (2026-12-25, `clearance.*`, DRC ile ortak): karşı
     netin sınıfı ve pad'in kendi açıklığı da sayılır. `.kicad_dru`'daki `track_width`, `via_diameter`,
     `hole_size` ve `diff_pair_gap` kurallarının `opt` değeri (hedef empedans) sınıftan önce gelir.
     `--classes`: farklı sınıflı, yarısı kurallı rastgele kartlarda KiCad 10 denetimiyle karşılaştırır.
     ctest `route_classes`, `shove_classes`, `pair_ruled`, `pair_one_track`.
     Henüz yok: via ve pist uçlarını itmek, sürüklerken itme (KiCad'in "walkaround" / "highlight collisions" kipleri).
   - Kalemle çift çizme (2026-12-24, `pair_route.*`): çizgi çiftin ortasıdır, iki iz sınıfın genişliği
     ve aralığıyla birlikte gider, köşelerde aralık korunur, katman değişince iki via. Uçları pad, via ya
     da pist uçlarıdır (pistin ortasına bağlanmaz). Oracle `pair_route_check.py`: 24 kart, 288 çift, KiCad
     10 DRC'sinde yeni ihlal yok.
   - Kalan: zaman alanı ayar profilleri; seyrek noktalı çizgide köşede küçük çıkıntı kalabilir.
3. **YH2 — Uzunluk ve gecikme eşleme**
   - Katmana göre etkin Dk'dan yayılma hızı; uzunluk ve gecikme (ps); via ve pad-to-die dahil.
   - Eşleşmiş gruplar ve tolerans; Xnet (seri direnç/kapasitörden geçen net tek net sayılır).
   - Canlı zamanlama göstergesi; seçilen yolun uzunluğunu ayarlama (menderes) ve çift içi kayma
     ayarı; KiCad'in `tuning_pattern` biçimi.
   - Yapıldı (2026-12-25): uzunluk KiCad 10 gibi sayılır (`length.*`: pad içindeki parça kırpılır, via
     yüksekliği, `die_length`); `length`, `skew`, `via_count` kuralları DRC'de (`drc_length.*`, oracle
     `length_check.py`: 25 kural dosyası, 252 ihlal KiCad ile aynı); ayar üç biçimde (`tune.*`: tek iz,
     çiftin kısa izi, çiftin tamamı; oracle `pair_tune_check.py`); sınırlar net sınıfına göre uygulamadan
     yazılır (`length_rules.*`, `length_check.py --written`) ve ayar aracı hedefini bu kuraldan alır.
     KiCad'in vme-wren demosundaki 83 desenin 2'sine dokunulmaz: üyeleri tek bir çizgi oluşturmuyor.
   - Kalan: ps birimi, katmana göre yayılma hızı, Xnet, canlı gösterge.
4. **YH3 — Arayüz şablonları**
   - Hazır kural setleri: USB 2.0/3.x, PCIe, HDMI, Ethernet (100/1000BASE-T), DDR3/DDR4 (bayt
     şeritleri, fly-by), MIPI CSI/DSI, LVDS. Değerler yayımlanmış standartlardan ve üretici uygulama
     notlarından, kaynağı belgede yazılı.
   - Seçilen netlere bir dokunuşla uygulama (net sınıfı + eşleşme grubu + empedans hedefi).
5. **YH4 — Tasarım sırasında analiz** (ön koşul: bakır dolgu, bölüm 4)
   - Segment empedans haritası: hedeften sapan bölümler (genişlik değişimi, referans düzlem boşluğu).
   - Dönüş yolu: bölünmüş düzlem geçişi, referans katman değişiminde yakında dikiş via'sı yok.
   - Karışma tahmini (paralel uzunluk + aralık + katman), via saplaması ve backdrill kontrolü.
6. **YH5 — İleri hesap**
   - 2B kesit alan çözücü (sınır elemanı; iPad'de saniyeler içinde), frekansa bağlı Dk/Df.
   - Kayıp tahmini (dB/inç), sonra IBIS ile basit yansıma benzetimi; S-parametresi ve göz diyagramı
     en sona.

## 4. Temel eksikler (her durumda yapılacak, Allegro'dan bağımsız)

Faz 10 planındaki KiCad eşdeğeri işler; sıra Fatih'le ayrıca belirlenir:
- **Bakır bölge doldurma** (KiCad uyumlu: termal, boşluk, ada silme, öncelik) — YH4'ün ön koşulu.
- **İtmeli yönlendirici** (push & shove) — YH1'in ön koşulu; temeli 2026-12-13'te geldi (YH1), via
  itme ve sürüklerken itme kaldı.
- **3B görünüm** + STEP modelleri.
- Alt yüze yerleştirme, kütüphane düzenleyicileri, şemaya tel/etiket çizme, ODB++ / IPC-2581,
  hesap araçlarının genel dilimi (renk kodu, regülatör vb.).

## 5. Fatih'e açık sorular

- Ücretsiz / Pro sınırı: KiCad'de olanlar ücretsiz (önceki karar). KiCad'de olmayan yüksek hız
  özellikleri (YH3 şablonları, YH4 analizi, YH5 hesapları) Pro olsun mu?
- YH1'den önce itmeli yönlendiricinin temeli yapılmalı; bakır dolgu YH4'ten önce. Bu sıra uygun mu?
