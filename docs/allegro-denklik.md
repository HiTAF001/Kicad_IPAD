# Allegro'ya denklik — fark analizi ve plan

Fatih'in isteği (2026-12-08): "Allegro'dan bir farkı kalmasın, ona denk yapalım." Karşılaştırılan
ürün Cadence **Allegro X PCB Designer** (kısıt yöneticisi, yüksek hızlı tasarım, HDI ve analiz
araçlarıyla birlikte). Bu belge Netloom'un bugünkü durumunu Allegro'nun ana alanlarıyla karşılaştırır
ve kapanış sırasını önerir. Faz 10 planı (`docs/faz10-kicad-araclari.md`, KiCad'in araçları) bunun
alt kümesidir: KiCad'de olan her şey zaten bu yolun üstünde.

## 1. Gerçekçi çerçeve

- Allegro onlarca yıllık, çok büyük bir üründür. "Fark kalmasın" tek sürümlük iş değil, sürüm sürüm
  kapanan bir yol haritasıdır. Her aşama kendi başına kullanılabilir bir şey bırakmalı.
- **Dosya biçimi KiCad olarak kalır.** Kurallar `.kicad_pro` / `.kicad_dru`'ya, ayar desenleri
  `tuning_pattern` olarak, katman yapısı `stackup` olarak yazılır. Allegro'da olup KiCad biçiminde
  yeri olmayan şeyler (ör. bölgeye göre farklı katman yapısı) ayrı karar ister; KiCad uyumluluğu
  bozulmaz.
- **Doğrulama:** KiCad'de karşılığı olan her özellik KiCad 10'a karşı oracle'la (şimdiye kadarki
  gibi). Allegro ticari bir ürün ve elimizde yok; KiCad'de karşılığı olmayanlar yayımlanmış
  formüllere, standartlara (IPC-2141, IPC-2221/2152, IPC-7351) ve bilinen ölçüm sonuçlarına karşı
  sınanır. Allegro'nun kodu ve belgeleri kopyalanmaz; yalnız ne yaptığı referans alınır.
- iPad sınırları: alan çözücü (field solver) ve SI/PI benzetimi gibi ağır hesaplar en sona; önce
  formüle ve geometriye dayalı, anında sonuç veren kontroller.

## 2. Alan alan durum

| # | Allegro alanı | Netloom bugün | Büyüklük |
|---|---|---|---|
| A | Kısıt yöneticisi: net sınıfları, sınıftan sınıfa aralık, katmana göre kurallar, bölge kuralları, via listeleri | `.kicad_pro` net sınıfı kurallarıyla DRC; düzenleme ekranı ve `.kicad_dru` yok | M–L |
| B | Katman yapısı (stackup) ve empedans: kalınlık, εr, hedef Z0'dan genişlik | Stackup yalnız kayıpsız saklanıyor, okunmuyor; hesap yok | M |
| C | Yüksek hız: diferansiyel çift, uzunluk/gecikme (ps) eşleme, eşleşmiş gruplar, kayma (skew), uzunluk ayarı (menderes) | Net uzunluğu gösteriliyor (`netTrackLength`); geri kalanı yok | L |
| D | Etkileşimli yönlendirme: itme/kaydırma (push & shove), sarılma, çok hatlı (bus) yönlendirme, fanout, temizleme (gloss) | Pencil ile 45° iz, bakıra tutunma, otomatik via, kısa devre engeli; itme yok | L |
| E | Otomatik yönlendirici (Allegro PCB Router / Specctra) | Yok | M (DSN/SES ile Freerouting) – L (kendi) |
| F | Bakır şekiller: dinamik dolgu, termal bağlantı, düzlem bölme | Dolgu yok (dosyadaki eski dolgu basılıyor, uyarı var) | L |
| G | Yerleştirme: odalar (rooms), yeniden kullanım (replicate), hizala/dağıt, pin/kapı takası, alt yüze yerleştirme | Kütüphaneden ön yüze yerleştirme | M |
| H | Kütüphane: padstack, footprint ve sembol düzenleyiciler | Üretici (Faz 9) + tarayıcı | L |
| I | HDI ve ileri üretim: mikrovia, kör/gömülü, yığılı/kaydırılmış via, via-in-pad, backdrill, teardrop, gömülü parça, rigid-flex | KiCad via türleri okunuyor ve çiziliyor; düzenleme ve kuralları yok | L |
| J | DFM/DFA: halka genişliği, asit tuzağı, ince şeritler, maske köprüsü, test noktaları, montaj aralıkları | KiCad DRC kümesi; üreticiye özel kural paketi yok | M |
| K | Üretim çıktıları: Gerber X2, Excellon, ODB++, IPC-2581, IPC-D-356, delik tablosu, çizimler, panel | Gerber X2, Excellon, BOM, CPL, JLCPCB/PCBWay ön ayarları | M |
| L | Analiz: empedans haritası, kuplaj/karışma (crosstalk), dönüş yolu (return path), yansıma; PI/IR düşümü (Sigrity) | Yok | M (geometrik) – XL (benzetim) |
| M | 3B görünüm, STEP içe/dışa aktarma, MCAD işbirliği | Yok | L |
| N | Şema akışı: çapraz seçme, ECO, geri açıklama (back-annotation), varyantlar | Şema görüntüleme/düzenleme, "kartı şemadan güncelle"; tel çizme ve geri açıklama yok | M–L |
| O | Takım çalışması: aynı kartta eş zamanlı düzenleme, tasarım karşılaştırma | Konumlar (bulut klasörleri); Git + görsel fark Pro adayı | L–XL |
| P | Allegro dosyalarını açma (`.brd`, ikili ve kapalı biçim) | Yok | Araştırma (KiCad'in Fabmaster içe aktarımı ve açık okuyucular incelenir) |
| Q | Betik ve otomasyon (SKILL) | Yok | Sonraya |

## 3. Aşamalar (öneri sırası)

Her aşama bir sürüm; her birinde oracle'lı test, 11 dil, CI ekran görüntüsü.

1. **A0 — Kısıt yöneticisinin temeli + empedans** (Fatih'in seçtiği ilk iş bunun içinde)
   - Stackup okuma (katman kalınlıkları, εr, bakır kalınlığı) ve gösterme.
   - Empedans hesabı: mikroşerit, stripline, topraklı eş düzlemli, kenar kuplajlı diferansiyel;
     iki yönlü (genişlik → Z0, hedef Z0 → genişlik); seçili izin empedansı seçim bilgisinde.
   - Net sınıfı ekranı (genişlik, aralık, via, diferansiyel çift aralığı), `.kicad_pro`'ya yazma.
   - `.kicad_dru` özel kurallarını okuma ve DRC'de uygulama (KiCad'e karşı oracle).
   - Hesap araçlarının ilk dilimi (Faz 10 bölüm 7): küçük ve bağımsız, aynı ekranda.
2. **A1 — Yüksek hız**
   - Diferansiyel çift tanıma (`_P/_N`, `+/-`), çift kuralları ve DRC (aralık, bağlanmamış uzunluk,
     kayma).
   - Uzunluk ve gecikme ölçümü (εr'den yayılma hızı, via uzunluğu dahil), eşleşmiş gruplar.
   - Seçilen yolun uzunluğunu ayarlama (menderes, `tuning_pattern`), sonra çift içi kayma ayarı.
3. **A2 — Bakır şekil doldurma**: KiCad uyumlu dolgu (termal, boşluk, ada silme, öncelik). Dönüş yolu
   ve DFM kontrolleri buna dayanır.
4. **A3 — Etkileşimli yönlendirici**: itme/kaydırma, diferansiyel çift yönlendirme, fanout; Specctra
   DSN dışa / SES içe aktarma (bilgisayarda Freerouting ile otomatik yönlendirme).
5. **A4 — Üretim ve DFM**: ODB++, IPC-2581, IPC-D-356 (KiCad 10'un `kicad-cli` çıktılarına karşı),
   delik tablosu ve çizimler, JLCPCB / PCBWay yetenek kurallarıyla DFM paketi, panel.
6. **A5 — Kütüphane düzenleyicileri**: padstack, footprint, sembol (Faz 10 bölüm 2 ve 4).
7. **A6 — 3B ve ileri üretim**: 3B görünüm + STEP, alt yüze yerleştirme, kör/gömülü/mikro via
   düzenleme ve kuralları, backdrill, teardrop.
8. **A7 — Analiz**: empedans haritası, kuplaj ve karışma tahmini, dönüş yolu kontrolü (bölünmüş
   düzlem geçişi, referans değişimi); alan çözücü ve benzetim en son.
9. **Uzun vade**: eş zamanlı takım düzenlemesi, Allegro `.brd` okuma, rigid-flex, betik.

## 4. Fatih'e açık sorular

- Ücretsiz / Pro sınırı: KiCad'de olanlar ücretsiz (önceki karar). KiCad'de olmayan Allegro
  düzeyi özellikler (ör. A7 analizleri, Git + görsel fark) Pro olsun mu?
- A0'ın ardından sıra (A1 → A2 → A3 önerildi) uygun mu?
