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
| Katman yapısı düzenleyici, malzeme kütüphanesi (Dk/Df, frekansa göre) | Var | Stackup yalnız kayıpsız saklanıyor |
| Empedans: hedef Z0 / Zdiff'ten katmana göre genişlik ve aralık | Var (alan çözücü) | Yok |
| Empedans güdümlü net sınıfları ve kurallar | Var | `.kicad_pro` genişlik/aralık okunuyor, düzenleme yok |
| Diferansiyel çift tanıma, aralık toleransı, bağlanmamış uzunluk, faz/kayma | Var | Yok |
| Diferansiyel çift yönlendirme (aralığı koruyarak, ortak via) | Var | Yok (tek iz çizme var) |
| Uzunluk ve gecikme (ps) kuralları, katmana göre yayılma hızı, via ve pad-to-die dahil | Var | Net iz uzunluğu gösteriliyor |
| Eşleşmiş gruplar (toleranslı), Xnet (seri dirençten geçen net), pin çiftleri | Var | Yok |
| Canlı zamanlama göstergesi (hangi net kısa/uzun, renkli) | Var | Yok |
| Otomatik-etkileşimli gecikme / faz ayarı (menderes) | Var | Yok |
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
   - `.kicad_dru` okuma ve DRC'de uygulama (KiCad'e karşı oracle).
2. **YH1 — Diferansiyel çiftler**
   - Tanıma (`_P/_N`, `+/-`, `P/N`), çift kuralları; DRC: aralık, bağlanmamış uzunluk, kayma.
   - Pencil ile çift yönlendirme: aralık korunur, ortak via deseni, çifti birlikte taşıma.
   - Ön koşul: itmeli yönlendiricinin temeli (izler birbirini itmeden çift çizmek pratik değil).
3. **YH2 — Uzunluk ve gecikme eşleme**
   - Katmana göre etkin Dk'dan yayılma hızı; uzunluk ve gecikme (ps); via ve pad-to-die dahil.
   - Eşleşmiş gruplar ve tolerans; Xnet (seri direnç/kapasitörden geçen net tek net sayılır).
   - Canlı zamanlama göstergesi; seçilen yolun uzunluğunu ayarlama (menderes) ve çift içi kayma
     ayarı; KiCad'in `tuning_pattern` biçimi.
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
- **İtmeli yönlendirici** (push & shove) — YH1'in ön koşulu.
- **3B görünüm** + STEP modelleri.
- Alt yüze yerleştirme, kütüphane düzenleyicileri, şemaya tel/etiket çizme, ODB++ / IPC-2581,
  hesap araçlarının genel dilimi (renk kodu, regülatör vb.).

## 5. Fatih'e açık sorular

- Ücretsiz / Pro sınırı: KiCad'de olanlar ücretsiz (önceki karar). KiCad'de olmayan yüksek hız
  özellikleri (YH3 şablonları, YH4 analizi, YH5 hesapları) Pro olsun mu?
- YH1'den önce itmeli yönlendiricinin temeli yapılmalı; bakır dolgu YH4'ten önce. Bu sıra uygun mu?
