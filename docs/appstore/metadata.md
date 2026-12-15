# App Store metadata

Text to paste into App Store Connect. Limits: name and subtitle 30 characters, keywords 100,
promotional text 170, description 4000. Keep "KiCad" out of the name, subtitle and keywords
(App Review guideline 2.3.7: third-party trademarks in metadata); naming it in the description as
the file format, with the trademark note at the end, is fine.

## App information

| Field | Value |
|---|---|
| Name | Netloom (fallback if taken: Netloom PCB) |
| Bundle ID | `io.github.hitaf001.netloom` |
| SKU | `netloom` |
| Primary language | English (U.S.); also Turkish |
| Category | Productivity; secondary Education |
| Price | Free |
| Age rating | 4+ (answer "None" / "No" to every question) |
| Copyright | 2026 Fatih Yenigün |
| Support URL | https://github.com/HiTAF001/Kicad_IPAD/issues |
| Marketing URL | https://github.com/HiTAF001/Kicad_IPAD |
| Privacy policy URL | https://github.com/HiTAF001/Kicad_IPAD/blob/main/PRIVACY.md |
| App privacy | Data Not Collected |
| Encryption | None beyond Apple's (`ITSAppUsesNonExemptEncryption` = NO, already in Info.plist) |
| Content rights | Contains third-party content: yes (KiCad demo files, CC BY-SA 4.0); you have the rights: yes |

## English (U.S.)

**Subtitle:** PCB and schematic editor

**Promotional text:**
View, check and edit printed circuit boards and schematics on iPad: draw tracks with Apple Pencil,
run a design rule check and export Gerber files for manufacturing.

**Keywords:**
pcb,schematic,gerber,drc,circuit,electronics,footprint,eda,netlist,layout,ecad,routing,bom

**Description:**

Netloom opens, checks and edits printed circuit boards and schematics on iPad. It reads and
writes KiCad files (.kicad_pcb boards from KiCad 4 to 10, .kicad_sch schematics from KiCad 6 to
10) and keeps everything you do not change byte for byte, so the files go straight back to the
desktop.

BOARDS
• KiCad colours, layer order and stroke font; layer panel and a view from the bottom
• Tap any pad, via, track, footprint or zone for its details; highlight a whole net
• Search footprints and nets, measure distances, see pad numbers and net names as you zoom in
• Ratsnest of unrouted connections, updated after every edit

EDITING
• Move, rotate and delete footprints; change reference, value, track width and via size
• Draw tracks and vias with Apple Pencil: clean 45° segments that snap to copper, automatic vias
  on layer changes, and no track that would short two nets
• Tracks of other nets in the way are pushed aside, keeping their clearance
• Unlimited undo and redo; save in place or save a copy

CHECK AND MANUFACTURE
• Design rule check with the rules from the project file: clearance, shorts, holes, board edge,
  courtyards, unconnected items and more; tap a finding to jump to it
• Gerber X2, Excellon drill, BOM and pick-and-place files in one ZIP, ready for any fab
• Gerber viewer for files from any CAD tool, to inspect them layer by layer before ordering

HIGH-SPEED DESIGN
• Board stackup editor with a material library; impedance and delay of the selected track
• Impedance calculator for microstrip, stripline, coupled pairs and coplanar waveguide, with a
  built-in field solver
• Target impedance per net class, saved as KiCad design rules
• Differential pair checks (gap and uncoupled length) and the track width, via and hole rules of
  the project's .kicad_dru file in the design rule check

SCHEMATICS
• Hierarchical sheets, nets worked out by KiCad's rules, follow a net across sheets
• Move, rotate, mirror and delete symbols, labels and wires; change reference and value
• Update the board from the schematic, with missing footprints taken from your library folder

NEW BOARDS
• Start a 2, 4 or 6 layer board with an outline and place footprints from a footprint library
  with a preview

Your files stay on your device or in the storage you choose (iCloud Drive, OneDrive and others
through the Files app). No account, no ads, no tracking, no network access.

Available in English, Turkish, German, French, Spanish, Italian, Finnish, Russian, Japanese,
Korean and Simplified Chinese.

KiCad is a registered trademark of LF Projects, LLC. Netloom is not affiliated with or endorsed by
the KiCad project.

**What's New:** First release.

## Turkish

**Subtitle:** PCB ve şema düzenleyici

**Promotional text:**
Baskı devre kartlarını ve şemaları iPad'de incele, kontrol et ve düzenle: Apple Pencil ile pist
çiz, tasarım kontrolü yap ve üretim için Gerber dosyalarını çıkar.

**Keywords:**
pcb,şema,devre,elektronik,gerber,drc,footprint,baskı devre,kart tasarımı,netlist,eda,bom,lehim

**Description:**

Netloom, baskı devre kartlarını ve şemaları iPad'de açar, kontrol eder ve düzenler. KiCad
dosyalarını okur ve yazar (KiCad 4–10 .kicad_pcb kartları, KiCad 6–10 .kicad_sch şemaları);
değiştirmediğin her şeyi bayt bayt korur, dosyalar doğrudan masaüstüne geri döner.

KARTLAR
• KiCad renkleri, katman sırası ve yazı tipi; katman paneli ve alttan görünüm
• Pad, via, pist, footprint ya da bölgeye dokun, bilgisini gör; bütün neti vurgula
• Footprint ve net ara, mesafe ölç, yakınlaştıkça pad numaralarını ve net adlarını gör
• Bağlanmamış bağlantıların ratsnest'i, her düzenlemeden sonra güncellenir

DÜZENLEME
• Footprint taşı, döndür, sil; referans, değer, pist genişliği ve via ölçüsünü değiştir
• Apple Pencil ile pist ve via çiz: bakıra tutunan temiz 45° pistler, katman değişince otomatik
  via, iki neti kısa devre yapacak pist eklenmez
• Yoldaki başka netlerin pistleri açıklıkları korunarak yana itilir
• Sınırsız geri al / yinele; yerinde kaydet ya da kopya kaydet

KONTROL VE ÜRETİM
• Proje dosyasındaki kurallarla tasarım kontrolü (DRC): açıklık, kısa devre, delik, kart kenarı,
  courtyard, bağlanmamış öğeler ve daha fazlası; bulguya dokununca oraya gider
• Gerber X2, Excellon delik, BOM ve dizgi (pick-and-place) dosyaları tek ZIP'te, her üreticiye hazır
• Herhangi bir CAD programının Gerber dosyaları için görüntüleyici: sipariş vermeden katman katman
  incele

YÜKSEK HIZLI TASARIM
• Malzeme kütüphaneli katman yapısı (stackup) düzenleyici; seçilen pistin empedansı ve gecikmesi
• Mikroşerit, stripline, kuplajlı çift ve eş düzlemli dalga kılavuzu için empedans hesabı,
  yerleşik alan çözücüyle
• Net sınıfına göre hedef empedans, KiCad tasarım kuralı olarak kaydedilir
• Tasarım kontrolünde diferansiyel çift kontrolü (aralık, bağlanmamış uzunluk) ve projenin
  .kicad_dru dosyasındaki pist genişliği, via ve delik kuralları

ŞEMALAR
• Hiyerarşik sayfalar, KiCad kurallarıyla netler, bir neti sayfalar arasında takip et
• Sembol, etiket ve telleri taşı, döndür, aynala, sil; referans ve değeri değiştir
• Kartı şemadan güncelle; eksik footprint'ler kütüphane klasöründen gelir

YENİ KART
• 2, 4 ya da 6 katmanlı kart, kart kenarı ve önizlemeli footprint kütüphanesinden yerleştirme

Dosyaların cihazında ya da seçtiğin depolamada kalır (Dosyalar uygulamasıyla iCloud Drive,
OneDrive ve diğerleri). Hesap yok, reklam yok, takip yok, internet bağlantısı yok.

Türkçe, İngilizce, Almanca, Fransızca, İspanyolca, İtalyanca, Fince, Rusça, Japonca, Korece ve
Çince (basitleştirilmiş).

KiCad, LF Projects, LLC'nin tescilli markasıdır. Netloom'un KiCad projesiyle bağı yoktur ve KiCad
projesi tarafından onaylanmamıştır.

**What's New:** İlk sürüm.

## Screenshots

iPad 13-inch (2064 × 2752, portrait), from the `ci-screenshots` branch
(`https://raw.githubusercontent.com/HiTAF001/Kicad_IPAD/ci-screenshots/<name>.png`), in this order.
The simulator PNGs have an alpha channel, which App Store Connect does not accept: flatten them to
RGB before uploading.

1. `2-pic-front.png` (board)
2. `7-net-highlight.png` (net highlighting)
3. `16-route.png` (drawing tracks)
4. `22-schematic.png` (schematic)
5. `32-schematic-edit.png` (schematic editing)
6. `30-pcb-update.png` (update PCB from schematic)
7. `17-drc.png` (design rule check)
8. `18-fab.png` (fabrication files)
9. `20-gerber.png` (Gerber viewer)
10. `28-new-board.png` (new board)

For the Turkish page use `15-turkish-help.png`, `19-turkish-drc.png`, `27-schematic-search.png` and
`31-turkish-library.png` where they fit. iPhone screenshots are only needed if the build includes
iPhone (`device_family` 1,2 in the workflow).

## App Review notes

No account or sign-in. To try the app without your own files, tap **Samples** on the first screen
and open "PIC programmer (2 layers)" (a board) or "PIC programmer schematic (2 sheets)". The pencil
button at the top right enters edit mode; the shield button in the toolbar runs the design rule
check and the box button makes the fabrication files. "New board" on the first screen starts an
empty board. The app has no network access and collects no data.
