# Netloom — Claude Code devir notu

Bu dosya Claude Code'a yeni oturumda bağlam verir (otomatik okunur). Son güncelleme: 2026-12-23.
Yayındaki sürüm 0.10.0 (`main`); 0.11.0 `phase-library`'de (haftalık planın yedi adımı) ve `phase-library-editors`'ta
(sağlamlık, tek dosyalı proje, KiCad'den kalan eksikler) hazırlanıyor, notları `docs/release-notes/v0.11.0.md`. Android
uygulaması `android/` altında, aynı çekirdek. Hedef sırası `docs/faz10-kicad-araclari.md` bölüm 5.
Yön: Fatih'in isteği, Allegro'ya denklik = **yüksek hızlı kart tasarımı** (`docs/allegro-denklik.md`,
aşamalar YH0–YH5). Bakır dolgu, 3B, itmeli yönlendirici "temel" işler (Faz 10 planı), Allegro'nun farkı değil.

## Kullanıcı tercihleri (önce bunlar)

- İletişim **Türkçe**. Kod, yorumlar, commit mesajları ve arayüz kaynak metinleri **İngilizce**.
- Dosya değiştirirken **eksiksiz, yapıştırılabilir** dosya ver; parça parça yama verme.
- Önce **hataları listele**, sonra düzeltmeleri.
- Adım adım ilerle; abartılı övgü yok; iddiaları ölçüm/test/kaynakla destekle.
- Windows tarafındaki komutlar **PowerShell** ile (kullanıcının PC'si: Windows, kullanıcı `fatih`).
- Token tasarrufu için uygunsa alt ajan kullan, ama ajan çıktısını doğrulamadan "bitti" deme.
- API anahtarlarını sohbete yapıştırtma; yerel ortam değişkeni ya da repo sırrı olarak tutulur.

## Proje

Netloom (geliştirici Fatih Yenigün): iPad için KiCad PCB/şema görüntüleyici ve düzenleyici.
SwiftUI + Metal arayüz, kendi yazdığımız taşınabilir **C++17 çekirdek** (KiCad kodu kopyalanmaz —
KiCad GPL, Netloom MIT lisanslı; davranışı anlamak için KiCad kaynağını okumak serbest).

- Repo: `github.com/HiTAF001/netloom` (eski adı `Kicad_IPAD`), dal `main`. Lisans MIT (2026-12-25'e kadar GPL-3.0-or-later + çift lisans; telif: Fatih Yenigün).
- Fatih geliştirmeyi 2026-12-25'te 0.11.0 ile bıraktı, repo arşivde. Yapılmayanlar `README.md`'de "Planned, not done".
- Ayrıntılı mimari ve doğrulama sonuçları: `docs/DEVELOPMENT.md` (İngilizce; "Architecture", "Testing the core on a desktop"). `README.md` İngilizce ürün sayfasıdır (2026-12-14).
- Uygulama ikonu: Netloom işareti (`branding/netloom-mark.png`, lacivert zemin) — bundan sonra
  hep bu. Eski marka adı 2026-12-14'ten beri projede hiçbir yerde geçmez (Fatih'in isteği);
  bundle ID `io.github.hitaf001.netloom`.

```
core/src/          C++ çekirdek: sexpr, board_parser, mesh, pick, document/edit (kayıpsız, undo),
                   connectivity, route, drc, fab, gerber, sch_parser, sch_mesh,
                   sch_connectivity (KiCad master bağlantı motorunun kuralları), sch_pick, i18n
core/include/kpcore.h   Swift'in kullandığı düz C arayüzü (kp_*)
App/               SwiftUI + Metal (LoadedBoard, BoardStore, ContentView, BoardRenderer, ...)
tools/kpcli.cpp    Masaüstü test aracı (stats, render, pick, edit, drc, fab, sheets, netlist, root, picksweep)
tools/i18n/        ui.tsv + core.tsv (çeviri tablosu), generate.py, deepseek_review.py
tools/oracle/      KiCad'e karşı doğrulama betikleri (aşağıda)
samples/           pic_programmer.{kicad_pcb,kicad_sch}, pic_sockets.kicad_sch, ecc83-pp.kicad_pcb
server/license/    Netloom Pro lisans sunucusu (Cloudflare Worker + D1, TypeScript; kendi README'si)
project.yml        XcodeGen tanımı (`MARKETING_VERSION` = sürüm); Xcode projesi CI'da üretilir
```

## Derleme ve test

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build
ctest --test-dir build --output-on-failure          # load_samples, edit_undo_roundtrip, sch_edit_undo_roundtrip, sch_edit_nets, fab_gerber_roundtrip,
                                                    # fab_presets, sch2pcb_roundtrip, place_roundtrip, eagle_samples, libgen_roundtrip,
                                                    # impedance_vectors, stripline_field, line_field,
                                                    # covered_microstrip, track_impedance, zrules_write, zrules_remove,
                                                    # stackup_edit_sublayers, stackup_edit_default, stackup_edit_reject,
                                                    # stackup_samples, dru_drc, dru_drc_rule,
                                                    # dp_drc, dp_drc_arc, dp_clearance, dp_pick,
                                                    # parse_teardrop_paren, edit_teardrop_paren, shove_cascade, shove_refused,
                                                    # stroke_shapes, antenna_unfinished, sch_bom, tune_meander, tune_no_room (tam liste: ctest -N),
                                                    # zone_fill_pour, zone_fill_planes, zone_fill_again, zone_add, zone_add_fill,
                                                    # libpack_roundtrip, model3d_codec, camera3d, scene3d_sample, scene3d_boxes,
                                                    # scene3d_own_models, scene3d_same_name, step_converter (Rust)
python3 tools/i18n/generate.py --check && python3 tools/i18n/generate.py && git diff --exit-code App/Localization

# lisans sunucusu (Node 24; global kurulum yok)
cd server/license && npm ci && npm test && npm run typecheck

# ASan/UBSan (seçenek adı NETLOOM_SANITIZE — eski KIPAD_SANITIZE YOK, o ad sessizce yok sayılır)
cmake -S . -B build-asan -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DNETLOOM_SANITIZE=ON && cmake --build build-asan
```

Kullanıcının Windows PC'sinde derleyici/CMake/WSL/gh yok: geçici bir Python venv'ine pip ile
`cmake`, `ninja`, `ziglang` kurulur, zlib 1.3.1 `zig cc` ile derlenir, CMake
`CXX="<zig.exe> c++"`, `-DCMAKE_AR`/`-DCMAKE_RANLIB` (`zig ar`/`zig ranlib` .cmd sarmalayıcıları),
`-DZLIB_INCLUDE_DIR`/`-DZLIB_LIBRARY` ile yapılandırılır (ASan yok). Ev ağı bağlantı başına
~45 KB/s: büyük indirmeler paralel aralık istekleriyle (+ sha256 kontrolü). Yerelde KiCad 10.0.4 var:
`C:\Program Files\KiCad\10.0\bin\kicad-cli.exe` (oracle için).

Sık kullanılan: `./build/kpcli netlist samples/pic_programmer.kicad_sch`,
`./build/kpcli render samples/pic_programmer.kicad_sch sch.png 1600 --sheet 1`,
`KPCLI_STRINGS=App/Localization/tr.lproj/Core.strings ./build/kpcli pick ...` (Türkçe çekirdek metinleri).

### Doğrulama betikleri (`tools/oracle/`)

Yollar `NETLOOM_WORK` ortam değişkeniyle verilir (KiCad deposu klonu, kicad-cli çıktıları vb.).
- `sch_net_compare.py` — şema netlerini KiCad referans netlistleriyle / `kicad-cli sch export netlist`
  ile karşılaştırır (son durum: master referanslarında 22/23, KiCad 7 ile 106/112; farklar docs/DEVELOPMENT.md'de).
- `sch_edit_nets.py` — `kpcli schedit` op'larını uygular; kicad-cli netlisti önce/sonra aynı mı
  (`--expect-diff` ile farklı mı) ve düzenlenmiş dosyada kpcli netlisti KiCad'inkiyle aynı mı.
- `sch_drag_sweep.py` — her sayfadaki her sembolü 4 yönde sürükler; KiCad'e göre kopan bağlantı
  sayar (2026-11-08, KiCad 10: 500 drag, 0 kopan; düzeltme öncesi 484'ün 196'sı kopuyordu).
- `sch_compare.py` — şema çizimini `kicad-cli sch export svg` ile piksel maskesi olarak karşılaştırır.
- `sch_sheet_check.py` — alt sayfa ve veriyolu (`kpcli schedit ... addsheet|sheetpins|bus|unfold`): rastgele
  şemalarda netler `kicad-cli` netlistiyle aynı mı, ERC'de boşta uç var mı, KiCad kaydedince korunuyor mu,
  geri alma bayt bayt mı (2026-12-23: 60/60). Yeni sayfanın dosyası kaydederken proje klasöründe oluşur;
  tek dosya açıkken "Farklı kaydet" bir klasör ister.
- `wks_check.py` — çizim sayfası (`.kicad_wks`, `core/src/drawing_sheet.*`): KiCad'in şablonları ve
  projelerin kendi sayfaları `kicad-cli` SVG'siyle aynı yerde mi (2026-12-23: 42/42).
- `page_check.py` — Sayfa ayarları (`kpcli edit|schedit ... page`, `core/src/page_settings.*`): KiCad'in
  python.exe'siyle çalışır; kâğıt ve antet KiCad'de aynı okunuyor mu, geri alma bayt bayt mı (2026-12-23:
  64/64; KiCad özel boyutu mil'e yuvarlar, pay 0,03 mm). ctest `page_settings`.
- `flow_check.py` — netin bakırında gerilim düşümü (`kpcli flow`, `core/src/copper_flow.*`): bakır, padler ve delikler
  pcbnew'den, çözüm scipy ile üçgenli sonlu eleman; ortak kod yok (2026-12-23: 86/86, en büyük fark %1,9, ızgara
  sıklaşınca %0,5). Harita `kp_flow_map` (24 renk basamağı; `kpcli flow ... map=1` alanları sayar), ekran
  `App/VoltageDropViews.swift` / `ui/VoltageDropViews.kt`, CI 91–93. numpy + scipy + shapely olan bir Python ile (`~/.turkce-cakisi/venv`).
- `picture_check.py` — resimden footprint (`kpcli picture`, `core/src/picture.*`): rastgele resimler pcbnew'e okutulur, çokgenler
  aynı pikselleri örtmeli, kendini kesmemeli, istenen genişlikte olmalı (2026-12-23: 240/240). KiCad'in python.exe'siyle.
- `image_check.py` — şemadaki ve çizim sayfasındaki PNG'ler (`core/src/png_image.*` okur, `image_tiles.*` tek renkli dikdörtgenlere
  böler; `kpcli pictures|pngcheck`): `--fixture samples/calc/png` her renk türü / derinlik / süzgeç / geçmeli dosyayı yazar (ctest
  `png_read`; Pillow'la da okunur), dosya adlarıyla ve `--made` ile yer ve boy `kicad-cli`'nin SVG'siyle karşılaştırılır (eski
  sürümler yoğunluğu 300 dpi sayar; 2026-12-23: 7 demo + 32 dosya, en çok 0,0001 mm).
- `calc_check.py` — hesap araçları (`kpcli calc`, `core/src/calc_tools.*`; iki uygulama formu çekirdekten çizer):
  aynı standartlardan ayrı yazılmış ikinci hesap, rastgele girdiler (2026-12-23: 3 × 560/560);
  `--fixture samples/calc/tools.txt` ctest `calc_tools` dosyasını yazar (sondaki elle yazılmış satırları koru).
- `tune_check.py` — uzunluk ayarı (`kpcli edit ... tune|untune`): KiCad 10 net uzunluğunu 1 µm'ye kadar aynı buluyor mu,
  DRC'de yeni ihlal var mı, `generated` deseni KiCad kaydında duruyor mu; `--patterns` KiCad'in kendi desenlerini yeniden
  ayarlar (2026-12-23: 5 kart, hepsi tamam; vme-wren'de 83 desenin 2'sine dokunulmaz, üyeleri tek çizgi değil).
  KiCad'in python.exe'siyle.
- `pair_tune_check.py` — çiftin uzunluğu (`tuneskew`, `tunepair`): rastgele çift kartları (`--boards N --seed S`) ya da
  KiCad'in kendi çift desenleri (`--patterns KART...`); uzunluk, fark ve DRC KiCad 10'a sorulur. KiCad'in python.exe'siyle.
- `pair_route_check.py` — çifti kalemle çizme (`kpcli edit ... pair`): rastgele kartlarda KiCad 10 DRC'si yeni ihlal
  buluyor mu, iki net de bağlandı mı (2026-12-24: 24 kart, 288 çift, 0 sorun). KiCad'in python.exe'siyle.
- `length_check.py` — `.kicad_dru` uzunluk / kayma / via sayısı kuralları: her ihlal KiCad 10 DRC'siyle aynı mı
  (2026-12-24: 25 kural dosyası, 252 ihlal); `--nets KART...` net uzunlukları; `--written` uygulamanın net sınıfı
  sınırlarından yazdığı kurallar (`length_rules.*`, 5 durum); `--fixture samples/calc/length` ctest dosyaları.
- `bom_compare.py` — şemadan malzeme listesi (`kpcli bom`), KiCad 10 `sch export bom` ile satır satır; `--mutate`
  DNP / BOM dışı işaretlerini sembollere ve sayfalara da koyar (2026-12-23: 174/177 aynı, 3 bilinen fark).
- `drc_compare.py`, `drc_pairs.py`, `kicad_drc*.py`, `kicad_unconnected.py` — DRC / ratsnest.
- `fab_compare.py`, `gerber_roundtrip.py`, `gerbv_corpus.py` — üretim dosyaları ve Gerber okuyucu.
- `verify_edit.py`, `edit_sweep.py`, `route_test.py`, `route_viz.py`, `add_track_test.py` — düzenleme/rota.
- `shove_check.py` — YH1: itmeli yönlendirici. Sentetik kartlar (pcbnew ile): paralel, zincirleme,
  45°, köşe ve itilmemesi gereken 6 durum (kesişen, yolda pad / via, kilitli, serbest uç, ortadan
  bağlanan dal); `kpcli edit ... shove` sonrası KiCad 10 DRC'si (bölgeler yeniden doldurulur):
  yeni açıklık / kısa devre / kesişme yok, bir bağlanmamış eksik. `--demos`: KiCad demo kartlarında
  pad'den pad'e bir çizgi silinir ve yana kaydırılmış bir çizgiyle yeniden çizilir; yönlendiricinin
  kendi "çok yakın" uyarısı dışında yeni ihlal ya da kopukluk olmamalı. `--classes 60 --seed 7`: netleri
  farklı net sınıflarında (açıklık, genişlik, via) ve pad'leri kendi açıklığında olan rastgele kartlarda
  her şey sınıftan (genişlik 0, açıklık -1), yarısı itmeden: temiz denen rotada KiCad ihlal bulmamalı,
  "çok yakın" denende bulmalı; kartların yarısında `.kicad_dru` boyut kuralları da var. `--fixture samples/calc/shove`
  ctest fikstürlerini yazar. KiCad'in python.exe'siyle.
- `sch_add_symbol.py` — şemaya sembol: KiCad 10 kütüphanesinden rastgele (ya da `--all` hepsi) sembolleri
  boş sayfalara `kpcli schedit ... symbol` ile koyar; KiCad 10 ERC'sinde `lib_symbol_mismatch` yok mu (önce
  bozulmuş bir kopyayla ERC'nin karşılaştırdığı doğrulanır), netlistte her sembol doğru kütüphane/adla
  var mı, `sch upgrade --force` sonrası kütüphane kopyası ve sembol aynı mı. `--version 20231120|20250114`:
  eski dosyada KiCad'in yükselttiği hâl, Netloom'un KiCad 10 dosyasına yazdığıyla aynı mı (2026-12-18:
  her sürümde 100/100; `--all`: 22.776 sembolün 22.774'ü aynı, ilk turda KiCad 7'nin `Sim.Enable "0"`
  alanlı 30 Graphic sembolü farklıydı → KiCad'in kuralı eklendi, Device+Graphic 568/568). Kalan 2 sembolün
  adında "π" var: Windows komut satırı kpcli'ye "?" verir (uygulamalar UTF-8 geçirir). Yerleşen sayfanın
  her bloğu KiCad'in kendi kaydıyla bayt bayt aynı, yalnız KiCad sembolleri UUID'ye göre sıralar. Tel üzerine
  bırakma, iki kez kullanılan sayfa, `Sim.Enable`, KiCad 7 reddi: ctest `sch_add_symbol_*` (fikstürler
  `samples/calc/sym`, KiCad 10 ERC + netlist ile denetlendi).
- `place_check.py` — Faz 8: `kpcli newboard` + `edit outline/place` ile KiCad 10 kütüphanesinden rastgele
  footprint'ler (bölge/grup/metin kutulu olanlar dahil) 10 açıda yerleştirir; pcbnew'in kendi yerleştirmesiyle
  pad/alan/metin/çizim/bölge 1 nm'ye kadar karşılaştırır (2026-11-28: 417 footprint, 0 fark).
- `sch_pcb_update.py` — sch2pcb'yi KiCad 10'a karşı sınar: şema/kart düzenler, `kpcli sch2pcb` uygular,
  önce/sonra parity DRC + pcbnew ile pin/nitelik/alan karşılaştırır (KiCad'in python.exe'siyle çalıştır).
- `eagle_compare.py` / `eagle_sch_compare.py` — Eagle kart / şema okuyucusu; kart KiCad 10'un
  `pcb import --format eagle` çıktısıyla öğe öğe, şema netleri aynı tasarımın içe aktarılan kartının
  pad netleriyle (KiCad'in python.exe'siyle; 2026-11-29: 5 tasarım, 128/128 net).
- `asan_corpus.sh` — tüm korpusu ASan derlemesiyle açar (son: 451 kart + 482 şema temiz).
- `tools/fuzz.cpp` + `tools/fuzz.py` (oracle değil, KiCad gerekmez) — bozuk dosyalar: `kpfuzz` bir dosyayı
  tohumla (hep aynı biçimde) bozar, uygulamanın yaptığı her şeyi yapar (aç, çiz, seç, denetle, düzenle, geri
  al, kaydet, yeniden aç); `fuzz.py` çoğunu birden çalıştırıp bulguları çekirdekteki yere göre toplar.
  ctest `damaged_*` (tür başına 200 dosya). Dosyadan gelen sayı `int`'e çevrilecekse `N::integer()` ya da
  `LimitNumber`; uzunluk `N::num()` (±22 m), iç içe liste en çok 200 (`sexpr.h`).
- `stackup_compare.py` — YH0: `kpcli stackup` çıktısını pcbnew'in yükle+kaydet stackup'ı ve IPC-2581
  εr/tanδ değerleriyle karşılaştırır (kartları geçici klasöre kopyalar: pcbnew `.kicad_prl` bırakır;
  `--synthetic DIR`; 2026-12-08: 19/19 aynı). KiCad'in python.exe'siyle.
- `fd_line.py` — YH0: mikroşerit (kaplamalı / gömülü) ve CPW/CPWG için 2B alan çözücü, çekirdekteki
  `field_solver.cpp` ile aynı yöntem (daha ince ızgara); `samples/calc/line_field.txt` buradan.
- `fd_stripline.py` — YH0: stripline için 2B sonlu fark alan çözücü (Richardson, `--offset`,
  `--kpcli` ile karşılaştırma); `samples/calc/stripline_field.txt` buradan. KiCad'in python.exe'siyle
  (numpy); 0,0025 mm ızgarada bir durum ~10–60 dk.
- `zrules_check.py` — YH0: `kpcli zrules`'ın yazdığı net sınıfı genişlik kurallarını KiCad 10 DRC'si
  uygular mı (`track_width` ihlalleri = Netloom'un [min, maks] dışı saydığı izler; `--synthetic` 4 katmanlı
  kart, çift dahil; hedefler kaldırılınca kullanıcı dosyası bayt bayt). KiCad'in python.exe'siyle.
- `stackup_edit_check.py` — YH0: `kpcli stackupedit` sonucunu KiCad 10 aynı okuyor mu (pcbnew
  yükle+kaydet + IPC-2581, `stackup_compare.py`'yi kullanır), istenen değerler, kart kalınlığı, dosyanın
  geri kalanı, KiCad'de kaydedince korunma (2026-12-10: 6/6). KiCad'in python.exe'siyle.
- `dru_drc_check.py` — YH0: `.kicad_dru` boyut kuralları (track_width, via_diameter, hole_size) Netloom
  DRC'sinde: her ihlal (öğe, önem, kural adı, sınır, değer) KiCad 10 DRC'siyle aynı mı; 34 durum
  (sentetik kart = ctest `dru_drc` fikstürü, pic_programmer, ecc83-pp; 2026-12-10: 34/34). KiCad'in
  python.exe'siyle.
- `dp_drc_check.py` — YH1: diferansiyel çift DRC'si (aralık, bağlanmamış uzunluk, çiftin iki neti
  arası açıklık) KiCad 10 DRC'siyle ihlal ihlal: sentetik kartta 16 çift / 15 kural durumu (2026-12-11:
  15/15), `--demos` KiCad'in 10 çiftli demo kartı (kendi kurallarıyla), `--demos --tight` aynı kartlar
  sıkı çift kuralıyla (3189 ihlal, hepsi aynı), `--only edges` tam pad kenarında biten pistler (160
  durum, hepsi aynı), `--reuse` KiCad'in önceki raporunu kullanır (Jetson
  kartında KiCad DRC'si ~10 dk), `--fixture samples/calc/dp` ctest fikstürünü yazar. KiCad'in
  python.exe'siyle; betik wx günlüğünü stderr'e yönlendirir (yoksa pcbnew eksik yazı tipi uyarısını
  görünmez bir pencerede bekler ve `LoadBoard` takılır).
- `zone_fill_compare.py` — bakır dolgu: her kart (ve `--variants all` ile bölge ayarları değiştirilmiş
  kopyaları) hem KiCad 10'un `ZONE_FILLER`'ı hem `kpcli zonefill` ile doldurulur; katman / net başına
  alan, yalnız KiCad / yalnız bizde olan bakır, ada, birleşen katmanlar (`zone_layer_connections`).
  Her kart ayrı süreçte (pcbnew ilk açtığı projenin kurallarını hatırlar). 2026-12-21: 17/17 kart
  %0,5 içinde. `zone_fill_fixture.py` ctest kartlarını (`samples/calc/zones`) yazar.
- `zone_edit_check.py` — `kpcli edit ... zone / zoneset / zoneoutline` sonrası KiCad 10 her ayarı aynı
  okuyor mu, dosyanın kalanı bayt bayt mı, doldurulan yeni bölge KiCad 5 bölgesi sayılıyor mu
  (KiCad 10 ve 9 dosyası + sürümü 8/7/6'ya çekilmiş kopyalar; 2026-12-21: 65/65).
- Empedans referansı `samples/calc/impedance_kicad10.txt`: KiCad 10 transline kodunun uygulama
  dışında derlenmiş hali (`~/.netloom-build/oracle/transline`, Fatih'in onayıyla; Netloom'a kod
  girmez). `kpcli zcheck <dosya> [tol] [--kinds ...]` karşılaştırır.
- `sch_annotate_check.py` — toplu numaralandırma: KiCad demolarında `kpcli schedit ... annotate x|y
  [reset]` sonrası kicad-cli netlisti öncekiyle aynı mı, yeni ERC türü çıkıyor mu ve her canlı sayfa
  örneğinde (`instances` / KiCad 6 `symbol_instances`) referans `?` kalmış, aynı birim iki kez ya da
  farklı parçaya verilmiş mi (kicad-cli 10'un ERC'si duplicate_reference / unannotated raporlamaz;
  2026-12-21: 15/15 demo, iki kipte).
- `sch_erc_score.py` — ERC'nin KiCad'e yakınlığı proje başına yüzde olarak (aynı / (KiCad +
  fazladan)); KiCad sonucu önbellekte kalır, tekrar çalıştırmak ~45 sn.
- `sch_erc_check.py` — şema ERC'si: KiCad demolarını (ve `--per-kind N` ile tel / bağlantı noktası /
  bağlantısız işareti / etiket silinmiş, etiket harfleri değişmiş, referansı ikilenmiş kopyalarını)
  `kicad-cli sch erc` ve `kpcli erc --json` ile denetler; (sayfa, tür, öğe konumları) karşılaştırılır,
  0,02 mm'ye kadar konum farkı yuvarlama sayılır. `--relative` değiştirilmiş kopyada yalnız özgün
  projede olmayan farkları, `--dump` bütün farkları JSON satırları olarak yazar.
- `apply_review.py` — tarayıcıda toplanan çeviri düzeltmelerini TSV'ye uygular.
- `group_edit_check.py` — kartta dikdörtgen seçim (`kpcli pickrect`) KiCad'in `HitTest(BOX2I)`'iyle,
  toplu taşı / döndür / sil (`kpcli edit ... moveitems|rotateitems|deleteitems`) pcbnew'in
  Move / Rotate / Delete'iyle (2 nm; çizimler içeriğe göre, damla bölgeleri hariç), geri al bayt bayt.
  Çevirme (`flipitems lr|tb`) pcbnew'in `Flip`'iyle (katman, ayna, pad katman kümeleri de). Fark çıkarsa
  Netloom'un dosyası da bir kez pcbnew'de yükleyip kaydedilir (KiCad kaydederken dokunulmamış öğeleri de
  değiştirir: CM5'te 5 footprint'in pad'leri, düz yükle + kaydet ile aynı fark); çevirmede uzunluk
  ayarı desenlerinin (`PCB_GENERATOR`) pistleri dışarıda kalır (KiCad kendi çevirdiği dosyayı bile her
  yüklemede farklı kuruyor, vme-wren / Jetson). Her kartın dikdörtgenleri kendi adıyla tohumlanır;
  argüman olarak kart verilebilir. 2026-12-22, 20 kart × 3 dikdörtgen: seçim 88/120 (farklar yazı
  kutuları, aşağıda), düzenleme 274/275, çevirme 109/110 (kalan: RoyalBlue'nun eğri kenarlı bölgesinde
  KiCad yay noktalarını çevirirken yeniden yuvarlıyor, en çok 12 nm), geri al 275/275 bayt bayt.
  KiCad'in python.exe'siyle.
- `clipboard_check.py` — kart panosu: Netloom'un kopyası pcbnew'de yüklenip kaydırılmış asıllarla ve
  KiCad'in kendi biçimleyicisinin (`PCB_IO_KICAD_SEXPR`) metniyle, yapıştırma pcbnew'in aynı öğeleri
  çoğaltmasıyla, KiCad'in metni Netloom'la yapıştırılınca da aynı mı (UUID'siz anahtarlar, 2 nm;
  yapıştırma hedef kartın dışına, KiCad üst üste binen bakırda neti her yüklemede farklı atıyor).
- `text_shape_check.py` — kart yazıları ve şekilleri: rastgele eklenen / düzenlenen yazı (parça
  alanları dahil) ve çizimler pcbnew'in aynı ayarları vermesiyle öğe öğe aynı mı, okunan özellikler
  pcbnew'inkiyle aynı mı, KiCad 10 dosyasında yazılan metin KiCad'in kaydettiğiyle harfi harfine aynı
  mı; KiCad 5–8 biçimleri için kendi küçük kartlarını üretir (`old`). 2026-12-22: 20 kartta düzenleme
  farkı yok; eklemede yalnız ters yönde verilen yayın orta noktası ≤ 40 nm (KiCad merkezi yuvarlar).
  KiCad her yüklemede yeniden kurduğu uzunluk desenleri (`generated`) dışarıda. KiCad'in python.exe'siyle.
- `rules_check.py` — tasarım kuralları ve net sınıfları (`kpcli rules`): KiCad 10 demolarının 17
  projesinde rastgele düzenlemeler; yazılan `.kicad_pro` KiCad'in diziliminde harfi harfine beklenen mi,
  pcbnew kısıtları, sınıfları ve genişlik listesini aynı okuyor mu, KiCad projeyi kaydedince korunuyor
  mu, kabul edilmeyecek değerler reddediliyor mu; projesiz kart da. KiCad'in python.exe'siyle.
- `pdf_check.py` — PDF çıktısı KiCad 10'un PDF'iyle (400 dpi, 1 piksel pay; pypdfium2 + numpy olan bir
  Python'la, yazılar KiCad'in python.exe'siyle silinir, çünkü KiCad PDF'te başka bir yazı tipi kullanır).
  2026-12-22: 17 demo kartının 15'i, 35 demo şemasının 32'si aynı. Kalanlar: KiCad çapı çizgisinden ince
  daireleri PDF'te fazla büyük basıyor (iki kart; Gerber'i bizimkiyle aynı); şemada resimler (o gün
  yoktu) ve net sınıfı renkleri Netloom'da yok. Bakırsız deliği KiCad bakır sayfasında
  dolu basar, Netloom (Gerber gibi) boş bırakır.
- `step_check.py` — STEP çıktısı KiCad 10'unkiyle; iki dosya da OpenCASCADE (`OCP` paketi olan bir Python)
  ile okunur. Çıplak kart: alan, merkez, atalet, kutu, geçerlilik (`--vias` via delikleriyle);
  2026-12-23: 19 demo kartının 19'u, ikisinde de. `--parts KLASÖR` (KiCad'in 3dmodels'i): parçaların
  kutuları referansla; ortak 822 parçanın 821'i yerinde (kalan: aynı adlı iki dosya). Kartın kopyasında
  `.wrl` → `.step` yapılır, KiCad 10 yalnız STEP dağıtır ve VRML'de hata verir.
- `sch_clipboard_check.py` — şema panosu, `kicad-cli` ile (şemada pcbnew yok): Netloom'un kopyası
  kaynağın başlığıyla sarılıp `sch upgrade` ile KiCad'e yükletilir, kaydırılmış asıllarla öğe öğe
  (UUID'siz) karşılaştırılır; yapıştırma (aynı sayfada boş yere ve başka bir demoya) sonrası `sch upgrade`,
  sonuç eksi hedef = kopyalanan öğeler, `sch export netlist` ile yapıştırılan sembollerin kendi aralarındaki
  bağlantıları kaynaktakiyle aynı, `sch erc` ile çift referans yok (2026-12-22: 92 şema × 3 dikdörtgen
  240/240 kopya, 480/480 yapıştırma, 388/388 netlist; benim tekrarım 22 şema × 6 dikdörtgen 114/114,
  228/228, 182/182). `kicad-cli 10.0.4 sch upgrade`, `(path "/")` içeren tek başına dosyada çöküyor;
  betik o yolu sarmalayıcının kök UUID'sine çevirir (KiCad'in Paste'i de yeniden yazar).
  2026-12-22: 20 kart, 74 dikdörtgen, hepsi aynı. KiCad'in python.exe'siyle.
- `sch_group_check.py` — şemada toplu döndür / aynala: KiCad 10 demolarında bütün sayfa ve bağlı
  gruplar, kicad-cli netlisti önce / sonra (2026-12-22: 8 demo, 54/54).
- `cross_check.py` — ortak seçim iki yönlü; `--kicad-cli` ile hangi footprint'in bir sembole bağlı
  olduğu KiCad'in netlistiyle (sayfa yolu + uuid) ve pcbnew'in okuduğu `(path ...)` ile (2026-12-22:
  17 demo, 3907/4105 bağlı, 0 fark).
Bulut oturumunda KiCad 7 (`kicad-cli`, `pcbnew` Python) ve KiCad deposu kurulmuştu; yerelde
gerekirse yeniden kur. Oracle sonuçları hep bir **referansa** (KiCad'in kendi çıktısı) dayanmalı.

## Kurallar

- C++ stili KiCad'e benzer: `aParam`, `m_member`, parantez içinde boşluk `f( x )`, 4 boşluk,
  her `if`/`for` sonrası boş satır. Sınıf/işlev başına kısa İngilizce açıklama.
- Yeni arayüz metni → `ui.tsv`; çekirdek metni (Tr("...")) → `core.tsv`. **10 dil** (tr, de, fr, es,
  it, fi, ru, ja, ko, zh-Hans) + İngilizce kaynak = 11. Ayırıcı ` ‖ `. Sonda boşluk olan anahtar
  olmaz (ör. `Tr("File") + ": "`). Yer tutucular `%@`, `%lld`, `{0}` her dilde aynı olmalı.
- iOS'ta sayı kutusu `.numberKeyboard()` ister, `.keyboardType(.decimalPad)` değil (`App/NumberKeyboard.swift`):
  iPadOS 26'nın sayı penceresi, dışına ilk dokunuşta yalnız kapanır ve düğmenin dokunuşu kaybolur.
- Ağ adları KiCad gibi kaçışlı tutulur (`/` → `{slash}`); gösterirken `DisplayNetName` çözer.
- Şema "kartında": net indeksi = şema net indeksi + 1 (0 = yok), "footprint" = geçerli sayfanın
  sembolleri; seçim çizilen üçgenlerle (mesh bırakılmaz, `release_mesh` şemada atlanır).
- Commit mesajı İngilizce, kısa başlık + gövde. Push'tan önce ctest + `generate.py --check`.

## CI

`.github/workflows/build.yml`: Linux çekirdek testleri + çeviri kontrolü + önizlemeler; lisans sunucusu
testleri (`license-server` işi: npm test, typecheck, `wrangler deploy --dry-run`); macOS'ta
imzasız IPA (`latest` ön sürümüne yüklenir); iPad simülatöründe 51 ekran görüntüsü
(`-NetloomOpenSample`, `-NetloomDemo`, `-NetloomPanel` argümanlarıyla; yeni ekran → `shoot` satırı ekle;
33 = Pro ekranı, `-NetloomPro YES -NetloomPanel pro`). 72–75 iPhone simülatöründe çekilir (iPad kapatıldıktan
sonra): üst çubuk dar ekrana sığmalı.
- `robust.yml` ("Robust"): `phase*` push'unda bütün ctest'ler ASan + UBSan ile, sonra 12 dakika boyunca her
  seferinde başka bozuk dosyalar; sonuç `ci-robust-tests-<dal>` dalında (`tests.log`, `damaged.log`, `files/`).
- Ekran görüntüleri `ci-screenshots` dalına force-push edilir: `git fetch origin +ci-screenshots:ci-screenshots`.
- CI `main`'e ve `phase*` dallarına push'ta çalışır; faz dalının görüntüleri `ci-screenshots-<dal>`
  dalına gider (`latest` sürümü yalnız main'den). Yerelde `gh` yok: durum için REST
  (`api.github.com/repos/HiTAF001/Kicad_IPAD/actions/runs?branch=phase7`, kimliksiz saatte 60 istek —
  çabuk biter), bitişi `ci-screenshots-<dal>` dalının son commit mesajındaki SHA'dan anlamak daha ucuz.
- `gh release` (GraphQL) bu ortamda engelliydi; REST kullan:
  `gh api -H "Accept: application/octet-stream" repos/HiTAF001/Kicad_IPAD/releases/assets/<id> > Netloom.ipa`
- Runner kuyruğu yüzünden iptal olan iş: `gh run rerun <id> --failed`.
- **Sürüm yayınlama:** `project.yml` `MARKETING_VERSION` + `docs/release-notes/v<sürüm>.md`, sonra
  `v<sürüm>` etiketini push et → `build.yml` kalıcı sürümü `Netloom-<sürüm>.ipa` ve SHA-256 ile
  yayınlar (etiket ≠ MARKETING_VERSION ise hata; etikette ekran görüntüsü işi çalışmaz).
  Etiket push'u da dışa dönük: önce Fatih'e sor. İlk sürüm v0.8.0 (2026-11-28), sonra v0.9.0 (2026-12-08), v0.10.0. `kp_core_version` (`core/src/kpcore.cpp`) da aynı numara.
- `appstore.yml`: elle çalıştırılır. 4 sır (`APPLE_TEAM_ID`, `ASC_KEY_ID`, `ASC_ISSUER_ID`,
  `ASC_KEY_P8`) varsa bulut imzalı arşiv + App Store Connect'e yükleme (varsayılan yalnız iPad);
  yoksa, ve `project.yml` / `Support/` değişen main push'larında, imzasız arşiv + paket kontrolü.
  İmzalı kısım hesap olmadan denenmedi. Fatih'in ücretli Apple hesabı yok (2026-11-28); adımlar
  `docs/appstore/CHECKLIST.md`, mağaza metinleri `docs/appstore/metadata.md`, gizlilik
  `PRIVACY.md` + `Support/PrivacyInfo.xcprivacy` (yeni "required reason" API kullanırsan ekle).
- `translations.yml`: elle çalıştırılan DeepSeek çeviri incelemesi (`DEEPSEEK_API_KEY` sırrı **yok**, şu an çalışmaz).

- `touch.yml` (2026-12-23): `UITests/` testlerini iPhone 17 ve iPad'de, **iOS 27** simülatöründe gerçek
  dokunuşlarla çalıştırır (`xcode-27` çalıştırıcısı; uygulama iOS 26 SDK'sıyla derlenmiş gibi işaretlenir,
  çünkü iOS davranışı derlenen SDK'ya göre seçer). Resimler, `test.log`, çökme raporları ve testlerin yazdığı
  `.netloom` dosyaları `ci-touch-<dal>-iphone|ipad-bars|screens|files` dallarına gider (her sınıf bir parçada). Ekran görüntüsü bir düğmenin
  **göründüğünü** gösterir, çalıştığını göstermez: yeni düğme / ekran → bir dokunma testi de.
  Tek tek çalışan ekranlar da yetmez: boş projeden üretim dosyasına kadar bütün yolu `testNewProject` ve Android'de
  `taps.py`'nin `new_project` bölümü yürür (telefonda: `NETLOOM_TAPS_PKG=io.github.hitaf001.netloom.deneme
  NETLOOM_TAPS_SIZE=720x1612 python android/ci/taps.py KLASÖR new_project`). Bu geçmeden sürüm verilmez.
  Ekrandan geniş bir çubuk bütün ekranı yana iter (geri ve kaydet düğmeleri dışarıda kalır, iPhone'da düzenleme
  kullanılamazdı): çubuklar `ToolRow`, liste + ayrıntı ekranları `ListAndDetail` (`App/ToolRow.swift`) ile yazılır.
  Testler, dağıtılan uygulama gibi en iyileştirilmiş (Release) derlemeyle ve telefondaki kadar küçük, 1 MB'lık ana iş
  parçacığı yığınıyla çalışır (`tools/set_main_stack.py`; simülatörün kendi yığını 8 MB). 2026-12-24'te
  `ContentView`'da tek zincirdeki 57 değiştirici iPhone'da uygulamayı açılışta kapattı, bütün simülatör testleri
  geçmişti: SwiftUI her değiştiriciyi görünümün türüne ekler, Swift bu türü özyinelemeyle çözer (kat başına ~14 KB).
  Uzun zincir `.erased()` (`App/ErasedView.swift`) ile bölünür; `tools/check_view_chains.py` en çok 14'e izin verir.
  Dosya kaydetme yalnız `.fileSaver` (`App/FileSaver.swift`) ile: önce "Netloom klasörüne / Konum seç…" sorar. Sistemin
  dosya penceresi ayrı bir programdır, dolana kadar boş (koyu temada siyah) sayfadır; kaydetme ona bağlı kalmaz.
  Pencere `asCopy: false` ile açılır (geçici dosya taşınır): `true` ile iOS 27 "İkisini de sakla"da eski dosyanın üzerine
  yazdı ve klasörü bildirdi. Yedek kural: `SavedFile.find` eski adı taşıyan dosyayı asla yeni saymaz, yeni dosya yoksa
  boş bir adla kendisi yazar. Testleri diske bakar (`SaveTests`). Pencerenin açılacağı klasör seçilemez (`directoryURL` etkisiz).

## Durum

### Sağlamlık ve tek dosyalı proje (dal `phase-library-editors`, 2026-12-23)

- **Kaydedilmemiş iş kaybolmaz:** `App/Recovery.swift` / Android `core/Recovery.kt`. Son düzenlemeden 2 sn
  sonra ve arka plana geçerken bütün açık dosyaların kopyası uygulamanın kendi klasörüne yazılır (önce `.new`,
  sonra yer değiştirme); kaydedince ya da "Kaydetmeden devam et" denince silinir. Başlangıç ekranında "Kaydedilmemiş
  iş" kartı. Geri gelen belge `kp_doc_mark_unsaved` ile kaydedilmemiş sayılır; ctest `unsaved_work`.
- **`.netloom`:** `core/src/archive.*` (`kp_project_unpack|pack|check`, `kpcli project`, ctest `project_archive`).
  Okuyucu katıdır: ya her dosya ya hata (CRC, şifreli, klasör dışına çıkan ad, tekrar eden ad reddedilir).
  iOS `App/ProjectFile.swift`: dosya uygulamanın çalışma klasörüne açılır, `projectFolderURL` orasıdır, her
  kayıttan sonra tek dosya yeniden yazılır. KiCad projesi içeren ZIP de proje olarak açılır; kaydederken kendi
  dosyası sorulur, ZIP'e dokunulmaz. Android `core/ProjectContainer.kt` + `ui/ProjectFileViews.kt`: aynı davranış,
  çalışma klasörü `filesDir/work/<uuid>` (`file:` adresi; `SafTree` / `FileReader` / `FileWriter` onu da okur).
  Telefonda denendi (2026-12-23): kaydet, aç, düzenle, üzerine yaz, uygulama kapanınca geri getir, Windows'un
  `\` ayırıcılı ZIP'i, KiCad klasörü olarak kaydet; yalnız düzenlenen dosyalar değişti, gerisi bayt bayt aynı.

**Faz 6** (`83df3e2`): tamam — şema görüntüleyici, KiCad master kurallarıyla şema netleri,
seçim/vurgu/arama, alt sayfalar, proje modu (klasörde hem kart hem şema varsa geçiş; diğer görünüm
`ParkedView` olarak düzenlemeleriyle bekler). Son düzeltme: `decodeBase64` UB (UBSan buldu).

### Faz 7 + 8 — `main`'de (2026-11-28, `phase7`'den fast-forward, `latest` IPA 0.8.0)

`phase7` = main + `phase7-schedit` + `phase7-sch2pcb` birleşimi + Faz 8 + uygulama ekranları.
Eski dallar (`phase7`, `phase7-schedit`, `-alt`, `-sch2pcb`, `ci-screenshots-phase7`) artık yalnız
tarih; silinebilir (sor).
- Çekirdek: şema belgesi/düzenleme (`sch_document.*`, `sch_edit.*`, `kpcli schedit`), "Update PCB
  from Schematic" (`sch_to_pcb.*`, `kpcli sch2pcb [--fp-dir]`, oracle 27/27), Faz 8 (`place.*`, oracle
  417 footprint 0 fark). Ayrıntı: yukarıdaki betikler ve `kpcore.h`'deki Phase 7 / Phase 8 blokları.
- Uygulama: `SchematicDocument.swift` (kp_sch_doc), `FootprintLibrary.swift` (seçilen klasör yer
  imiyle hatırlanır + paketteki örnek .kicad_mod'lar), `PlacementViews.swift` (yeni kart, kenar,
  kütüphane tarayıcı, Update PCB sayfası), `SchematicEditBar` (`EditViews.swift`). Şemada "Düzenle"
  dosyalardan kp_sch_doc kurar (proje / örnek / tek dosya); `schDocument` yalnız şema görünürken
  `BoardStore`'da, kart görünümündeyken `ParkedView` içinde durur. Kayıt: proje klasörüne (klasörden
  açıldıysa) ya da tek dosyanın üzerine, yoksa "Farklı kaydet" bütün sayfaları klasöre çıkarır.
- CI ekran görüntüleri 28–32 (yeni kart, kütüphane, Update PCB, Türkçe kütüphane, şema düzenleme).

Kalan (öneri sırası): arka yüze yerleştirme (flip), kütüphane kimliği
değişince footprint değiştirme, KiCad 11 (affine) kartlarına yerleştirme, çizerek kart kenarı,
ASan korpus taraması (Linux/macOS).

### Faz 10 — KiCad'in bütün araçları (plan: `docs/faz10-kicad-araclari.md`)

Fatih'in kararı: KiCad'in araçlarının hepsi ücretsiz çekirdekte; eklenti yöneticisi yerine yalnız
fabrikaya uygun çıktılar. İlk iş (2026-11-29, `phase10-fab` dalı): üretici ön ayarları
(`FabPreset`, `kp_board_fab_preset`, `kp_fab_zip_board`, `kpcli fab --preset jlcpcb|pcbway`,
ctest `fab_presets`). JLCPCB: Protel uzantıları, BOM `Comment,Designator,Footprint,LCSC Part #`
(satır başına ≤200 ref), CPL `Designator,Mid X,Mid Y,Rotation,Layer`; alt yüzde açı `180 − açı` +
eklenti alanlarındaki kaydırma (Fabrication Toolkit / JLC eklentisi kuralı). PCBWay: kendi BOM
sütunları, yalnız SMD CPL. Oracle: KiCad 10 `pcb export pos` ile video + pic_programmer demolarında
249 parça (104 alt yüz) 0 fark; Protel uzantıları `pcb export gerbers` ile aynı; genel çıktı bayt bayt
değişmedi. Uygulama: fabrika sayfasında üretici seçici, Gerber ZIP / BOM / CPL ayrı kaydetme, bölgeli
kart düzenlendiyse "dolgular güncel değil" uyarısı. Swift Windows'ta derlenmedi (CI derler).
Sıradaki: Fatih'in seçimine göre (plan belgesi 5. bölüm).

### Gömülü KiCad kütüphanesi (dal `phase-library`, 2026-12-17; `phase-android`'den ayrıldı)

KiCad'in 15.435 footprint'i (155 kütüphane) uygulamanın içinde: tek dosya `footprints.nlpack`, 11,6 MB.
- Çekirdek `libpack.*`, `kp_libpack_*`, `kpcli libpack footprints|check|info|search|extract`, ctest
  `libpack_roundtrip`. Paket repoya girmez (`library-packs/`, gitignore); `tools/library/README.md`.
  CI iki uygulama için `.github/actions/library-packs` ile KiCad'in 10.0.4 etiketinden üretir.
- Android: sıkıştırılmadan asset (`jni_library.cpp`, `FootprintPack`), `-Pnetloom.libraryDir`. iPad:
  bellek eşlemeli `NSData` (`LibraryPack.footprints`, `project.yml` `optional: true`), CI 43 (`-NetloomLibrarySearch`).
- Kullanıcının klasöründeki aynı adlı kütüphane önce gelir; orada olmayan footprint paketten okunur
  ("Update PCB" de). Paket yoksa uygulama eskisi gibi örneklerle çalışır.
- Lisans CC-BY-SA 4.0: `THIRD_PARTY_NOTICES.md`; Pro'ya kilitlenemez.
- Semboller (2026-12-18): KiCad'in 22.776 sembolü (222 kütüphane) `symbols.nlpack`, 9,2 MB (tür 1;
  türetilen semboller `extends` ile, `kp_libpack_symbol` üst sembolle birleştirir). Çekirdek
  `sym_library.*` (KiCad'in yazım düzeni bayt bayt, `FlattenSymbol`, sürüm dönüştürme; KiCad deposu
  kütüphaneleri `.kicad_symdir` klasörü olarak tutar, `JoinSymbolFiles` kurulumdaki gibi birleştirir) ve
  `SchAddSymbol` (yukarıdaki oracle). Uygulamalar: şema düzenleme çubuğunda "+" → sembol tarayıcı
  (kütüphane, arama, önizleme, birim, açı), sembol sayfanın ortasına 1,27 mm ızgarada konur ve seçilir;
  iPad `App/SymbolViews.swift` + `LibraryPack.symbols`, Android `ui/SymbolViews.kt` + `core/SymbolLibrary.kt`.
  CI 47–48 (iPad `-NetloomDemo symbols|placesymbol`, Android `--es demo symbols|placesymbol`).
- Sembolün footprint'i (2026-12-18): alan penceresinde (şemada "Sembol alanları") Footprint satırı ve
  "Kütüphaneden seç" (footprint tarayıcısı seçme kipinde: iPad `FootprintBrowserSheet(onPick:)`, Android
  `chooseSymbolFootprint` + `footprintPicking`/`pickedFootprint`, alan paneli açık kalır).
  Çekirdek `kp_board_symbol_field` okur, `kp_sch_edit_set_field` yazar; değer ve footprint KiCad'deki
  gibi parçanın bu sayfadaki tüm birimlerine yazılır (ctest `sch_field_units`, KiCad netlist'iyle
  denetlendi). Alanlar sırayla ayrı düzenlemeler (`pendingSchematicEdits`). CI 49 `symbolfields`.

### 3B görünüm (dal `phase-library`, 2026-12-17)

Ücretsiz çekirdekte (modeller CC-BY-SA; Pro'ya kilitlenemez). KiCad'in 7.241 modeli üçgen olarak tek
dosyada: `models.nlpack`, 14 MB. Paket yalnız KiCad 10 kurulu PC'de üretilir (`tools/library/README.md`);
CI onu bu deponun `library-packs-10.0.4` sürümünden (2026-12-24'ten beri yayında) SHA-256 ile alır, alamazsa örnek kartların
20 modeliyle (`samples/calc/models.nlpack`) derler (uyarı verir; `v*` etiketinde hata).
- Çekirdek: `model3d.*`, `outline.*`, `scene3d.*`, `camera3d.*`, `kp_scene3d_*` / `kp_camera3d_*`;
  `kpcli render3d | check3d | libpack models|modelsfor|checkmodels`. Çizim tarifi `kpcore.h`'de (yüz
  adımları = stencil, parçalar = örnekleme + derinlik). Kamera hesabı çekirdekte: iki uygulama aynı davranır.
- Android: `scene_renderer.cpp`, `jni_scene.cpp`, `BoardScene.kt`, `Board3DView.kt`, `Board3DScreen.kt`.
  iPad: `BoardScene.swift`, `Board3DView.swift` (Metal), CI 44–46 (`-NetloomDemo view3d`).
- Pakette olmayan modeller (2026-12-18): **STEP çevirici** `core/step` (Rust, bağımlılık yok, `step.cmake`,
  C arayüzü `netloom_step.h`) + `part_models.*` / `kp_part_models_*`. Karta gömülü (`kicad-embed:`, zstd)
  ve proje klasöründeki STEP dosyaları (ada göre, uzantı ve klasör önemsiz; `.stp`, `.stpz`, `.step.gz`)
  çevrilir; bulunamayan parça yarı saydam kutu. **VRML 2.0** (`vrml.*`, 2026-12-18): kart `.wrl` istiyorsa o dosya
  çizilir, aynı adlı STEP yalnız yedektir (EasyEDA'nın STEP'i başka yerde ve yönde durur). Birim 0,1 inç; en dıştaki
  ölçekli `Transform`'dan sonrası mm (KiCad'in kuralı; oracle `tools/oracle/vrml_compare.py`). Montaj STEP'inde çocuk,
  ilişkinin ilk ya da ikinci ucu olabilir (SolidWorks); ürün yapısı belirler (`components()`). **STL / OBJ**
  (`mesh_files.*`, 2026-12-18): birim mm; aynı adlı dosyalarda yedek sırası STEP, WRL, OBJ, STL. KiCad STL/OBJ
  okumaz: karta `.stl` yolu yazan parça KiCad'de modelsiz görünür. Biçim içerikten anlaşılır. Model sırası (2026-12-18): KiCad
  kütüphane yolu (`FindLibraryModel`) -> projenin kendi modeli -> KiCad'in aynı adlı modeli (`FindModel`);
  projenin `SOT-23.step`'i KiCad'inkiyle aynı parça olmayabilir (ctest `scene3d_same_name`). Uygulamada `PartModels.kt` /
  `PartModels.swift`. CMake'te Rust yoksa çevirici kapalı derlenir (CI'da hata); Android hedefleri
  `rustup target add ...`, iPad'de Xcode adımı `tools/build_step_ios.sh`. Oracle: KiCad'in 7.241 modeli,
  0 hata, 83'ünde > %1 fark. Test kartları `samples/calc/step`, `samples/calc/mesh`. Telefonda (TECNO BG7n, 2026-12-18): StickHub
  16 -> 0 kutu, ~2,4 sn; vme-wren 168 -> 4 kutu, ~6,5 sn, 10 fps (kutularla 13-15); CM5 ~4,6 sn, 75 fps.
- Kart kenarı kapalı değilse dikdörtgen. 3B'de seçim yok.
- Oracle `tools/oracle/scene3d_compare.py` (KiCad'in python.exe'siyle; 14 kart, 857/857 parça, en çok
  0,004 mm).

Haftalık plan (2026-12-21, 7 adım: dolgu, şema telleri / ERC, arka yüz + çoklu seçim, kart ayarları + yazı /
şekil, PDF + STEP, **düzenleyiciler**, anten): 6. adım `phase-library-editors` dalında. Footprint ve sembol
düzenleyicisi: `core/src/part_edit.*`, `part_footprint.cpp`, `part_symbol.cpp`; `kp_part_*`; `kpcli part |
partsweep`; `App/PartEditor.swift` (durum), `App/PartEditorViews.swift` (ekran), Android `core/PartEditor.kt`,
`ui/PartEditorViews.kt`, `jni_part.cpp`. Özellikler ekranı çekirdeğin alan listesinden kurulur: yeni alan yalnız
çekirdekte eklenir. Oracle `part_edit_check.py [--symbols]` (KiCad'in python.exe'siyle; betik `PAD.Mirror`
çağırmaz: ekranda ileti penceresi açar). CI ekran görüntüleri 67–70 (`-NetloomFootprint | -NetloomSymbol
"Kütüphane:Ad" -NetloomPartDemo select|draw|check`; Android `--es footprint | symbol`, `--es partDemo`).

7. adım, anten (aynı dal): `core/src/antenna.*` (formüller, ayarlama, footprint; `kp_antenna_*`), `core/em/` (Rust;
KarpelesLab `ems` / `csx`, MIT: ızgara, port, sonuçlar; `core/step` ile aynı kitaplığa bağlanır, `NETLOOM_STEP`
kapalıysa hesap yok, boyut ve footprint var), `kpcli antenna TÜR MHZ [--run | --tune] [--check]`;
`App/AntennaViews.swift`, Android `core/Antenna.kt`, `ui/AntennaViews.kt`, `jni_antenna.cpp`. Footprint düzenleyicide
açılır. openEMS (GPL) yalnız karşılaştırma için PC'de: fark %1–3. Yamanın bandı dar, FR-4'te verimi %45: normal.
CI ekran görüntüsü 71 (`-NetloomPanel antenna -NetloomAntennaDemo run`). PC'de Rust varsayılanı MSVC: derlemede
`RUSTUP_TOOLCHAIN=stable-x86_64-pc-windows-gnu` gerekir, yoksa `nem_*` / `ns_*` bulunamaz (Android'de sessizce onsuz derlenir: STEP modelleri kutu, anten hesabı yok).

### Netloom Pro (lisans sistemi) — kod hazır, kapalı, yayında değil (2026-11-28)

Kararlar (Gemini sohbeti + Fatih): KiCad eşdeğeri çekirdek hep ücretsiz; Pro **tek seferlik, ömür
boyu** (abonelik yok); öğrenciler okurken ücretsiz; ücretsiz kullanıcı hesap açmaz, hesap yalnız
Pro / öğrenci için (e-posta kodu, şifre yok); kendi sunucumuz Cloudflare'de.
- `App/License.swift`: `LicenseStore` — StoreKit 2 non-consumable `io.github.hitaf001.netloom.pro`
  (hesapsız satın alma, `AppStore.sync` ile geri yükleme, `Transaction.updates`), isteğe bağlı
  e-posta girişi, oturum + lisans belirteci Keychain'de, belirteç CryptoKit Ed25519 ile çevrimdışı
  doğrulanır. `isPro` = App Store || geçerli belirteç; şu an hiçbir şeyi kilitlemiyor.
- `App/ProViews.swift`: Pro sayfası (durum, satın al, geri yükle, giriş, çıkış, hesabı sil);
  araç çubuğunda Yardım'ın yanında. `project.yml`: `NetloomProEnabled: false` (gerçek Pro özelliği
  olana kadar **kapalı** kalmalı: Apple hiçbir şey açmayan IAP'yi reddeder), `NetloomLicenseServer`
  ve `NetloomLicensePublicKeys` boş. `-NetloomPro YES` (CI) açar. `Support/Netloom.storekit` = Xcode testi.
- `server/license`: Worker + D1; kod girişi (hash'li, 10 dk, 5 deneme, 60 sn bekleme, IP/adres hız
  sınırı, hesap sızdırmayan yanıt), Ed25519 imzalı belirteç (60 gün), yenile/çıkış/hesap sil,
  öğrenci lisansı **yalnız web sayfasında** (`/ogrenci`, akademik alan adı, yıllık), yönetici ucu
  (`ADMIN_TOKEN`, web satışı/hediye), App Review hesabı (`REVIEW_EMAIL` + `REVIEW_CODE`).
  Testler `node:test` + `node:sqlite` D1 taklidi (vitest yerine: indirme gerektirmiyor); ayrıca
  `wrangler dev` (workerd + yerel D1) üzerinde duman testi geçti.
- Uygulama web satışına / öğrenci / anahtar sayfasına bağlantı göstermez (3.1.1). Hesap uygulamadan
  silinir, Apple ile giriş bağı Apple'da iptal edilir (5.1.1(v)).
- **Master anahtarlar** (plan `master`: bütün özellikler, sonradan gelenler de, süresiz, cihaz
  sınırı yok): `NLM-` + 25 Crockford karakteri; sunucuda yalnız normalize anahtarın sha256'sı.
  İlk bağlandığı adrese ait, etiketle iptal, yalnız web sayfasında (`/anahtar`, `/key`) bağlanır.
  Özetler `scripts/seed-master-keys.mjs` (çıktı `*.seed.sql`, git dışı) ya da
  `/v1/admin/master-keys` ile yüklenir. **Anahtarlar, özetleri ve gerçek etiketleri repoya
  girmez**; Fatih'in özet dosyası PROJELER'de, repo dışında; testlerde/belgelerde genel etiketler.
  İnceleme anahtarı `REVIEW_EMAIL`'e önceden bağlanır, Apple'a anahtar verilmez, incelemeden sonra
  iptal.
- **Sosyal giriş:** Google (kimlik belirteci Worker'da JWKS ile), GitHub (OAuth App, birincil
  doğrulanmış adres), Apple (JWKS + nonce; yenileme belirteci `OTP_PEPPER`'dan türeyen anahtarla
  AES-GCM şifreli, yalnız silmede iptal için). Hesaplar doğrulanmış adresle birleşir; e-posta kodu
  yedek olarak kalır. Akış: doğrulayıcı + sha256 meydan okuması, 10 dk durum, 5 dk tek kullanımlık
  bilet (`netloom://auth?ticket=` ya da `/<sayfa>#ticket=`). Uygulamada Google/GitHub düğmeleri
  yalnız Apple ile giriş görünürken çıkar (4.8); `NetloomSignInWithApple: false` (ücretli hesap +
  entitlement gerekir). **`OTP_PEPPER` asla değişmemeli.**
- **E-posta:** Worker → Gmail SMTP 465 (`EMAIL_PROVIDER="smtp"`, ayrı Gmail hesabı + uygulama
  şifresi `SMTP_PASSWORD` sırrı; alan adı gerekmez, günde ~500). Oracle VM'de posta sunucusu
  olmaz (25. port kapalı, PTR yok); VPS reddedildi. Resend / Cloudflare alan adı gelince.
- Adres: `https://netloom-license.seyhanlabs.workers.dev` (`PUBLIC_URL`); hesapta başka Worker /
  D1 yok. wrangler `server/license`'ta yerel (`npx wrangler`), global kurulum yok.
- **Web sitesi** (2026-11-29, aynı Worker): tanıtım, fiyat (web 24,99 USD, tek seferlik), `/hesap`
  (e-posta kodu / Google / GitHub ile hesap açma, plan, cihazlar, silme), koşullar, iade, gizlilik
  (`PRIVACY.md`, `npm run sync-privacy`), iletişim; TR + EN. Ödeme sağlayıcısından bağımsız
  `src/checkout.ts` bağdaştırıcısı; `CHECKOUT_PROVIDER = ""` → satış kapalı (Fatih PayPal / Paddle
  araştırıyor). Uygulama siteye bağlantı vermez (3.1.1).
- Testler: `test/license.test.ts` + `test/sign-in.test.ts` + `test/site.test.ts` (59; sahte
  Google/GitHub/Apple `fetch`, sahte SMTP sunucusu), ortak `test/harness.ts`. Swift tarafı
  Windows'ta derlenmedi: CI (macOS) derler.
- **Bekleyen (Fatih'e sor):** push; Gmail hesabı + uygulama şifresi (sırrı kendisi girer);
  Cloudflare D1 + Worker oluşturma ve yayın; Google / GitHub OAuth uygulamaları; Paid Apps
  sözleşmesi, Pro fiyatı, ilk gerçek Pro özelliği (öneri: datasheet → kütüphane).
  Adımlar: `server/license/README.md`, `docs/appstore/CHECKLIST.md` bölüm 6.

### Çeviri incelemesi (DeepSeek) — beklemede

Çeviriler Claude tarafından yazıldı; ikinci görüş olarak DeepSeek incelemesi istendi, yapılamadı:
GitHub'da `DEEPSEEK_API_KEY` sırrı yok; kullanıcının PC'sindeki OmniRoute'ta (`localhost:20128`,
panel girişi gerekir) deepseek sağlayıcısı 402 (bakiye yok) / 401 verdi, ücretsiz model
(`oc/deepseek-v4-flash-free`) kullanılamadı. Bakiye/anahtar düzelince yerelde (PowerShell):

```powershell
$env:OMNIROUTE_API_KEY = "<OmniRoute panelindeki anahtar>"
python tools\i18n\deepseek_review.py --base-url http://localhost:20128/v1 `
    --key-env OMNIROUTE_API_KEY --model deepseek/deepseek-v4-pro --report review.md
python tools\i18n\generate.py --check
python tools\i18n\generate.py
```
Model kimliği OmniRoute panelinde ne görünüyorsa o (`deepseek/...`, `ds/...`). Betik yalnız
gerekçeli düzeltmeleri yazar; `review.md`'yi gözden geçirip commit et.

### Projeler ve konumlar (dal `phase-locations`, 2026-11-29) — main'e birleştirildi

Fatih'in fikri: kullanıcı istediği bulut sağlayıcısını bağlayabilsin. Apple'ın yolu kullanıldı:
Dosyalar uygulamasındaki her sağlayıcı (iCloud Drive, OneDrive, Google Drive, Dropbox, Nextcloud,
SMB, USB) dosya seçicide zaten var; Netloom kendisi internete bağlanmaz, gizlilik "veri toplanmaz"
kalır. Git bağlantısı sonraki adım (Pro adayı: sürüm geçmişi, görsel fark).
- `App/ProjectLocations.swift`: `LocationStore` — bağlı klasörler yer imi olarak (`NetloomLocations`),
  son açılanlar (`NetloomRecents`, 12; konum + göreli yol ya da seçici yer imi). Konum kökleri uygulama
  açıkken erişimde tutulur (içindeki projeler sonra okunup kaydedilir). `LocationScanner`: dosya
  indirmeden (`.immediatelyAvailableMetadataOnly`) proje arar; `.kicad_pro`/`.kicad_pcb` olan klasör
  proje, yalnız şema olan alt klasör üst projenin alt sayfası sayılır; iCloud `.ad.icloud` yer
  tutucuları "bulutta" görünür.
- `App/LocationsView.swift`: `LocationsSheet` (son açılanlar, konumlar, klasör bağla, kaydırıp kaldır),
  konumun projeleri (kart/şema, tarih, bulut simgesi). Araç çubuğu ve karşılama ekranında düğme;
  karşılamada son 5 öğe.
- `BoardStore`: klasörden açılan projede kart artık klasördeki dosyasına kaydedilir (önceden "Farklı
  kaydet"e düşüyordu; `.kicad_pro` kuralları da yükleniyor). Açık dosyaların değişiklik tarihleri
  izlenir (uygulama öne gelince + 20 sn'de bir): dışarıda değişince "Yeniden yükle / Benim sürümüm
  kalsın", kaydederken değişmişse "Diğer sürümün yerine kaydet / Farklı kaydet / Vazgeç".
  `FileReader` klasör okurken koordineli okur (buluttaki dosya önce iner), `.icloud` yer tutucularını
  indirir.
- `PrivacyInfo.xcprivacy`: dosya zaman damgası (3B52.1, C617.1). `PRIVACY.md` güncellendi, site
  kopyası (`src/privacy-text.ts`) eşitlendi.
- CI ekran görüntüleri 35–38 (34 = Faz 9 yeni parça) (`-NetloomDemoLocation YES -NetloomPanel locations|location`).
- CI: `phase-locations` dalında ilk denemede yeşil (76ee0e6, renk düzeltmesi b645cc2); birleştirmeden
  sonra çekirdek 8/8, lisans sunucusu 59/59, çeviri denetimi tamam.

### YH0 — katman yapısı ve empedans (`phase-yh0`, 2026-12-09; ilk kısım main'de 765d229)

Fatih'in yönü: Allegro denkliği = yüksek hızlı kart tasarımı; plan ve durum `docs/allegro-denklik.md`.
- Çekirdek: `stackup.*` (KiCad stackup'ı, yoksa KiCad'in varsayılan yığını; `TraceGeometryFor`: dış
  katman mikroşerit, iç katman stripline), `impedance.*` (mikroşerit, stripline, kuplajlı ikisi; hedef
  empedanstan genişlik), `kpcore.h` YH0 blokları, `kpcli stackup | zcalc | zcheck`.
- Uygulama: `App/ImpedanceViews.swift` (araç çubuğu menüsünde "Impedance", katman seçilince değerler
  stackup'tan), `LoadedBoard.stackup / traceGeometry(layer:)`. CI ekran görüntüsü 39.
- 2B alan çözücü (`field_solver.*`, `kp_field_*`, kpcli `fcvms|cpw|cpwg`, `_w` = genişlik): kaplamalı
  mikroşerit ve CPW/CPWG; uygulamada arka planda (`FieldLineSolver`, `.task(id:)`). Kaplamalı
  mikroşeridin kapalı formu `kp_calc_covered_microstrip` (kpcli `cvms`). Test verisi
  `samples/calc/line_field.txt` (oracle `tools/oracle/fd_line.py`, KiCad'in python.exe'siyle). CI 40.
- `samples/calc` test verisi uygulama paketine girmez (`project.yml` excludes).
- Seçim bilgisinde iz empedansı + gecikme (`pick.cpp` `addLineImpedance`, ctest `track_impedance`).
- Net sınıfı hedef empedans: `impedance_rules.*` + `kp_zrules_*` + `kpcli zrules` → `.kicad_dru`'da işaretli
  Netloom bloğu (dosya sonunda; KiCad'de son uyan kural kazanır). `App/NetClassImpedanceViews.swift`,
  `BoardStore.designRulesText / saveDesignRules`. Oracle `zrules_check.py`, CI 41
  (`-NetloomImpedanceTarget "50 90 0.15"`).
- Stackup düzenleyici: `SetStackup` / `FormatStackup` (`edit.cpp`), `materials.*`, `kp_edit_set_stackup`,
  `kpcli stackupedit`; `App/StackupEditorViews.swift`, `BoardStore.setStackup`. Yama yerinde, stackup'sız
  karta KiCad varsayılanı; malzemesiz katmana εr/tanδ verilirse malzeme "Custom" (KiCad yoksa atar).
  CI 42 (`-NetloomStackupEditor YES`).
- `.kicad_dru` Netloom DRC'sinde: `custom_rules.*` (kendi okuyucu), `DesignRules::custom`,
  `kp_board_drc_rules`, `kpcli drc --dru|--no-dru`; boyut kuralları + tek öğe koşulları; KiCad 10'un
  birleştirme kuralı (son uyan kural adlandırır, eksik min/maks önceki kurallardan, en son kart
  ayarından). Uygulanamayan kurallar DRC notunda. Uygulama: `BoardStore.designRulesSourceName`,
  DRC panelinde `.kicad_dru` içe aktarma. Ayrıntı `docs/allegro-denklik.md`.
- Kalan: clearance kısıtı ve B. koşulları (uzunluk / kayma / via sayısı 2026-12-25'te yapıldı).

### YH1 — diferansiyel çiftler (çift DRC'si main'de f410eaf, 2026-12-13)

- Çift DRC'si: `drc_diff_pair.*` (KiCad 10 davranışı, kendi kod; ayrıntı ve oracle sonuçları
  `docs/allegro-denklik.md` YH1). `custom_rules`: `diff_pair_gap`, `diff_pair_uncoupled`,
  `DiffPairBase`, `Find(..., aOther)` (iki öğeli kural iki yönlü). `drc.cpp`: iki yeni kod, net sınıfı
  `diff_pair_gap` / `diff_pair_width`, çift aralığı < sınıf açıklığı ise çiftin iki neti arası açıklık
  = çift aralığı. `board_parser`: `(generated (type tuning_pattern))` üyeleri `Track/ArcTrack::tuning`
  (KiCad bunları kuplajdan ve uzunluktan çıkarır). Seçim bilgisinde "Differential pair" (eş net).
- İtmeli yönlendiricinin temeli (dal `phase-yh1-route`, 2026-12-13): `shove.*` (kendi kod). Kalem
  rotasının önündeki başka net pistleri "çizgi" olarak (aynı net / genişlik / katman, iç
  eklemlerinde tam iki parça, pad / via yok; uçları sabit) yeni bakırın sekizgen zarfının
  etrafından yürütülüp yana itilir, sonra zarfa yakın kısa yollarla 45°'ye toplanır; itilen çizgi
  sıradakini iter. Pad, via, yay, grafik, kilitli pist (`Track::locked`) ve uzunluk deseni itilmez;
  ucu zarfın içinde kalan, rotayı kesen ya da kendi netinden bir bakırla bağı kopacak çizgi
  itilmez, rota eskisi gibi çakışmayı bildirir. `RouteRequest::shove`, `kp_route_build(..., shove)`,
  `kp_route_shoved`, `kp_route_shoved_old`; kayıt tek geri al adımı (`AddItems(..., aRemoveTracks)`).
  kpcli `edit ... shove LAYER W CLEARANCE N x y ...`. Uygulama: çizim çubuğunda ↔ düğmesi
  (varsayılan açık), önizlemede itilen pistler turuncu, ipucunda sayısı. Oracle `shove_check.py`.
- Açıklık (2026-12-25): `clearance.*` (`ClearanceRules`) = DRC'nin açıklık hesabı (iki sınıfın büyüğü,
  pad / footprint'in kendisininki, çift aralığı, kartın en azı); DRC, kalem, çift ve itme aynı kodu
  kullanır. `kp_route_build`: genişlik / via 0, açıklık < 0 = kurallardan (`kp_board_set_rules`:
  `.kicad_pro` + `.kicad_dru`); uygulamalarda varsayılan "Net sınıfından". Boyut (`ResolveSizes`, KiCad'in
  sırası): son uyan kuralın `opt` değeri (hedef empedans), yoksa sınıf (netin çifti varsa çift
  genişliği, tek pistte de), en az kartın en küçüğü. KiCad 10'un "tuning profile" genişlikleri yok.
- Kalan: itmede via'ları ve pist uçlarını taşımak.

### Bakır dolgu ve bölgeler (`phase-library`, 2026-12-21)

Kendi dolgu motorumuz (`zone_fill.*`, `zone_fill_hatch.*`, `copper_poly.*`; çokgen işleri
`core/third_party/clipper2`, Clipper2 2.0.1, Boost lisansı, Fatih'in onayıyla). `kp_zone_fill_*`,
`kp_edit_zone_fills` (dolgular + `zone_layer_connections` tek geri al adımı), `kpcli zonefill
[--check P]`. Bölge ekleme / ayar / kenar: `AddZone`, `SetZoneSettings`, `SetZoneOutline`,
`kp_edit_add_zone|set_zone|set_zone_outline`, `kpcli edit zone|zoneset|zoneoutline`. 20250210'dan eski
dosyalarda her bölgeye `(filled_areas_thickness no)` yazılır (yoksa KiCad dolguyu KiCad 5 gibi okur ve
bakırı min_thickness/2 şişirir). Uygulamalar: "Bölgeleri doldur", bölge çizme, bölge özellikleri.
Bilerek farklı: hatch deliğinde yalnız kalan via'nın bakırı bizde kalır.

### Arayüz yenileme (`phase-library`, 2026-12-21)

Bir kullanıcı arayüzü eski buldu, yazısız düğmelerin ne yaptığını sordu, tam ekranı aradı. Fatih'in
seçimi: düğme adı **basılı tutunca** çıkar (Android `ui/NamedIconButton.kt`, Material3 `TooltipBox`;
iPad `App/NamedIconButton.swift`, 0,5 sn basılı tutma adı gösterir, eylemi çalıştırmaz); kart bütün
ekranı kaplar, çubuklar yarı saydam üstünde yüzer (iPad'de kart açıkken sistem gezinme çubuğu yerine
yüzen üst çubuk + "Diğer" menüsü: Dosya / Görünüm / Araçlar; iOS 26'da `glassEffect`, öncesinde
`ultraThinMaterial`); Sığdır kartı çubukların arasındaki görünür alana ortalar. Tam ekran:
`isFullScreen` (kaydedilmez), çubuklar + sistem çubukları gizlenir, köşedeki düğme ya da Android'de
geri ile çıkılır; girerken bölge/pist çizimi ve ölçüm iptal olur. iPad'de `-NetloomFullScreen YES`
(CI 51). CI'nın iPad işleri artık en yeni Xcode'u seçer (macos-15'te Xcode 26.x).

### Şemada tel, etiket, numaralandırma, ERC (`phase-library`, 2026-12-21)

- Tel / etiket / bağlantısız işareti / bağlantı noktası iki uygulamada (Tel çiz, Ekle menüsü). Dokunuş
  pin ya da tel ucuna çekilir: `SchSnapPoint` / `kp_sch_snap`, kpcli `snapjunction|snapnoconnect`,
  ctest `sch_snap`. CI 52–53.
- Toplu numaralandırma: `SchAnnotate` (`sch_edit.cpp`), `kp_sch_edit_annotate`, `kpcli schedit ...
  annotate x|y [reset]`. Bütün sayfa örnekleri; sıralama önek, sayfa, X/Y, öbür eksen, uuid; boştaki
  en küçük numara; çok birimli parçalar (önek, kütüphane kimliği, değer) ile birlikte; iki kez verilmiş
  referans yalnız ilkinde kalır; hiçbir şey değişmezse başarı + 0 (geri al adımı yok). Fikstür
  `samples/annotate`, ctest `sch_annotate_*`. Uygulamada "Numaralandır" sayfası. CI 54.
- ERC: `sch_erc.*`, `kp_sch_erc` / `kp_erc_*` (`kp_erc_title` çevrilmiş kural adı), `kpcli erc ROOT
  [--json OUT]`; KiCad 10'un 20 denetimi, `.kicad_pro`'daki önem dereceleri, pin haritası, bağlantı
  ızgarası ve istisnalar. Fikstür `samples/erc` (her denetim ailesine bir şema; kicad-cli 10 ile
  aynı), ctest `erc_*`. Uygulamalarda "Elektrik Kuralları Denetimi" paneli (DRC paneli gibi; satıra
  dokununca sayfa değişir ve konuma gider, işaretler, "şema değişti" uyarısı), CI 55.
  Oracle `sch_erc_check.py`, yüzde `sch_erc_score.py` (KiCad sonucu önbellekte). 2026-12-22,
  KiCad 10.0.4: değişmemiş 15 demoda %99,6 (1595 ihlalin 1592'si; 12 proje birebir; kalan: vme-wren
  2 no_connect_connected, jetson 1 multiple_net_names, cm5_minima 1 fazla); 10 demonun 197 bozulmuş
  kopyasında (`--per-kind 1 --relative`) 194 aynı (farklar: küçük harfe çevrilmiş etikette
  multiple_net_names seçimi, referansı değişen parçada missing_unit, `~{...}` etikette label_dangling).
  İstisnalar: kicad-cli 10 `erc_exclusions`'ı **uygulamaz**, her kaydı ayrı bir "excluded" ihlal
  olarak ekler (uydurma uuid'li kayıt bile); KiCad'in arayüzü SCH_MARKER metnini (8 alan: kural,
  x, y (IU), ana / yan öğe uuid'si, üç sayfa yolu) birebir karşılaştırır. Netloom tür + öğe
  uuid'leri tutunca uygular (konumu bakmaz); bu yüzden oracle'da `project_rules` fikstürü 1 fark
  verir.

### Çoklu seçim, arka yüz, pano, ortak seçim (`phase-library`, 2026-12-22, hafta planı 3. adım)

- C API (`kpcore.h`, "several items at once" bloğu; `kpcore_select.cpp`): `kp_board_pick_rect`
  (KiCad 10: soldan sağa çizilen dikdörtgen yalnız tamamen içindekileri, sağdan sola dokunduklarını
  alır), `kp_board_selection_centre`, `kp_edit_move|rotate|flip|delete_items` (kartta birden çok öğe
  seçim kutusunun ortası etrafında döner/çevrilir, tek footprint kendi konumu etrafında; çevirme
  varsayılanı KiCad gibi sol-sağ), `kp_edit_place_footprint(..., back)`, `kp_sch_edit_rotate|mirror_items`
  (şemada ortaya en yakın yarım ızgara noktası, 0,635 mm), pano: `kp_doc_copy` / `kp_sch_doc_copy`
  (KiCad'in pano s-ifadesi; KiCad'e yapıştırılabilir), `kp_clipboard_kind`, `kp_edit_paste` /
  `kp_sch_edit_paste` (kartta referanslar korunur, şemada KiCad'in UNIQUE_ANNOTATIONS'ı),
  `kp_board_items_since`; ortak seçim `kp_cross_footprint` / `kp_cross_symbols`, 3B'de
  `kp_scene3d_pick` (`kp_instance3d.footprint`).
- Uygulamalar (iki uygulama aynı): düzenleme çubuğunda "Birden çok öğe seç" (sürükleme dikdörtgen
  çizer: içini alan mavi düz, dokunanı alan yeşil kesikli; dokunuş öğe ekler/çıkarır; grubu sürüklemek
  taşır), Kopyala / Yapıştır (iPad `UIPasteboard`, Android `ClipboardManager`; yapıştırılanlar son
  dokunulan noktaya gelir ve seçili olur), grupta döndür / diğer yüze çevir / aynala / sil, grup
  kartı (tür başına sayı, Odakla, Kopyala, Kes, diğer görünümde göster). Seçim kartında "Kartta göster"
  / "Şemada göster"; kart ↔ şema geçişinde seçili parça öbür görünümde de seçilir (`applyCrossProbe`,
  görünüm yüklendikten sonra); 3B'de seçili footprint'in parçaları turuncu, parçaya dokunmak seçer
  (iPad: örnek başına renk tamponu `buffer(3)`, Metal derinliği 0..1 ile ters izdüşüm). Footprint
  eklerken "Arka yüz" anahtarı. Demolar `multiselect`, `crossprobe`, `select3d`; CI 56–58.
- Çekirdekte durum (2026-12-22): kartta toplu taşı / döndür / sil ve dikdörtgen seçim (`edit.cpp`
  `MoveItems/RotateItems/DeleteItems`, `pick.cpp` `PickRect/SelectionCentre`; kilitli öğeler KiCad'in
  varsayılanı "Skip Locked Items" gibi atlanır, ölçü KiCad'in kutusuyla seçilir), şemada toplu döndür /
  aynala ve dikdörtgen (`sch_edit.cpp`, `sch_pick.cpp`, Antigravity'nin işi), ortak seçim
  (`MatchSchematicToBoard`, "yalnız kartta" footprint'ler de, KiCad referansla seçer), 3B seçim
  (`kp_scene3d_pick`, parça başına kutu + üçgenler, kartın yüzü ışını durdurur), arka yüze çevirme
  (`kp::FlipItems`, `kp_edit_flip_items`: KiCad'in F'si, sol/sağ ya da üst/alt; Antigravity'nin işi,
  ctest `flip_roundtrip`) ve arka yüze yerleştirme (`kp_edit_place_footprint(..., back)`, `kpcli
  placeback`, `place_check.py --back`), kart panosu (`kp::CopyItems` / `PasteItems`, `kp_doc_copy`,
  `kp_edit_paste`, `kp_clipboard_kind`; KiCad'in pano metni: `(kicad_pcb ...)` başlığı, öğeler aynen,
  başvuru noktası orijin; yapıştırmada her öğe ve alt öğe yeni UUID, footprint adı kalır, netler adla,
  eksik net eklenir, kartta olmayan katman reddedilir; Antigravity'nin işi, ctest `paste_roundtrip`,
  kpcli `copy` / `edit ... paste`). Şema panosu (`kp::SchCopyItems` / `SchPasteItems`, `kp_sch_doc_copy`,
  `kp_sch_edit_paste`; Antigravity'nin işi, ctest `sch_paste_roundtrip`, kpcli `schcopy` / `schedit ...
  paste`): KiCad 10'un pano metni başlıksız, önce `lib_symbols`, sonra öğeler aynen, başvuru noktası
  1,27 mm ızgaraya yuvarlanıp orijin, sembol `instances` yolu kopyalanan sayfaya göre `"/"`. Yapıştırma
  KiCad'in varsayılan Paste'i: yeni UUID'ler, referans boşsa kalır, doluysa kendisinden büyük ilk boş
  numarayı alır (çok birimli semboller birlikte; güç sembolleri `#PWR0nn`), sayfanın her yolu için
  instance, aynı adlı farklı kütüphane sembolü `_1`, `_2` ... adıyla eklenir (`lib_name`), tel ucu /
  pin var olan tele düşerse bağlantı noktası, sayfa sembolleri alt sayfa instance'larıyla (alt sayfa
  dosyası yoksa ya da sayfa kendini içeriyorsa reddedilir); `kp_board_items_since` şemada da çalışır.
  KiCad'in arayüzünde Netloom'un pano metnini yapıştırmak (ve KiCad'in metnini Netloom'a) elle
  denenmedi: oracle'lar KiCad'in okuyucusuyla (pcbnew / `kicad-cli sch upgrade`) yükler.
- 4. adım, çekirdek (dal `phase-library-text`, 2026-12-22): kart yazısı ve şekil ekleme / düzenleme
  (`kp::AddText`, `SetText`, `AddShape`, `SetShape`; `kp_doc_text_props`, `kp_edit_add_text`,
  `kp_edit_set_text`, `kp_doc_shape_props`, `kp_edit_add_shape`, `kp_edit_set_shape`,
  `kp_board_drawing_count`; `Text` / `Shape` `docChild` = parçanın kaçıncı çocuğu). Yalnız değişen alan
  yazılır, dosyanın sürümünün biçiminde (KiCad 5–10); dış çizgi yazılı (`render_cache`) yazının eski
  harfleri silinir. Yazı kutusu, tablo ve ölçü yazısı düzenlenmez. kpcli `drawings`, `edit ... addtext |
  settext | addshape | setshape`, ctest `text_shape_roundtrip`. Uygulamada: düzenleme çubuğunda yazı düğmesi ve şekil menüsü, seçim
  kartında özellik sayfaları (`App/DrawingViews.swift`, `ui/DrawingViews.kt`, `cpp/jni_draw.cpp`),
  CI görüntüleri 60 ve 61.
- 4. adım, tasarım kuralları (dal `phase-library-rules`, 2026-12-22; çekirdeği Antigravity yazdı):
  `project_rules.*`, `kp_rules_*`: `.kicad_pro` metnini yerinde düzenler (kısıtlar, net sınıfları,
  desenler, hazır genişlik / via / çift listeleri), dokunulmayan baytlar aynı kalır; proje dosyası yoksa
  en küçük geçerlisini üretir. Hazır listelerde ilk sıra her zaman "net sınıfından" demektir. Bir sınıfın
  çapı ile deliği birlikte değişirken sıra önemli: yeni çap eski delikten büyükse önce çap, değilse önce
  delik. ctest `rules_edit`. Uygulamada: menüde "Board setup" (`App/BoardSetupViews.swift`,
  `ui/BoardSetupViews.kt`, `cpp/jni_rules.cpp`); proje klasörden açıldıysa `.kicad_pro`'ya yazar, tek
  dosyada dışa aktarır. CI görüntüleri 62 ve 63.
- 5. adımın ilk yarısı, PDF (aynı dal, 2026-12-22): `pdf.*`, `vec_list.h`, `kp_sch_pdf`, `kp_board_pdf`,
  `kpcli pdf | pdfcheck`, ctest `pdf_output`. Çizgi olarak yazılır (resim değil), gerçek ölçekte, yazılar
  aranabilir (Type 3, boş harfler); şemada yer imleri ve alt sayfa bağlantıları. Şema ekrandakiyle aynı
  kodla çizilir (`Acc::rec`), kart katmanları kendi Gerber'inden (`GerberForLayer` → `LoadFabFiles`):
  film, üreticiye giden dosyadan farklı olamaz. Sayfa listesi `"B.Cu,Edge.Cuts;~F.Cu"`; `~` o sayfayı
  aynalar. Uygulamada: menüde "PDF output" (`App/PdfViews.swift`, `ui/PdfViews.kt`, `core/PdfOutput.kt`,
  `cpp/jni_pdf.cpp`): katman sayfaları, montaj çizimi, evde kart yapımı için film (siyah, 1:1, delme
  işareti, negatif, üst yüz aynalı). CI 64 ve 65.
- 5. adımın ikinci yarısı, STEP (aynı dal, 2026-12-23): `step_out.*`, `kp_board_step`, `kpcli step | stepcheck`,
  ctest `step_output`. AP214 montajı, mm, Z = 0 kartın arka yüzü. Kart birebir (düzlem + silindir);
  birbirine ya da kenara giren delikler Clipper'la ince çokgenden kesilir, yaylar geri bulunur
  (`withArcs`). Parçalar 3B görünümün üçgenlerinden: aynı düzlemdeki aynı renkli üçgenler tek yüz
  (`FaceBuilder`), kapalı kabuk = katı, renkler yüz yüz, her model bir ürün, adı referans. 12000
  yüzden fazlası ve modeli olmayan parça kutu olur, not düşülür. Sahnenin üçgenleri bırakılmamış
  olmalı (`kp_scene3d_release_meshes` yok): uygulamalar STEP için ayrı sahne kurar. Uygulamada: menüde
  "3D model (STEP)" (`App/StepViews.swift`, `ui/StepViews.kt`, `core/StepOutput.kt`, `cpp/jni_step.cpp`). CI 66.
  Eksik: yuvarlak yüzeyler küçük düzlemlerden (silindir tanıma yok), dosya bu yüzden KiCad'inkinden büyük olabilir.
- Bu sırada bulunan eski hatalar: aligned ölçünün çizgisi noktaların ters tarafına çiziliyordu (KiCad
  `(-dy, dx)` yönünde öteler; orthogonal +y / +x). KiCad 10 demolarındaki 37 ölçünün 37'si artık KiCad'in
  kutusuyla aynı. Footprint'in içindeki ölçüler (KiCad 11 öncesi dosyada kart koordinatında, bölgeler
  gibi) bir kez daha dönüştürülüyordu: Jetson kartının A3 modülünün 9 ölçüsü yanlış yerdeydi ve parça
  taşınınca / döndürülünce / çevrilince yerinde kalıyordu; çevrilen ölçünün `height` işareti de
  değişmiyordu (KiCad aligned'da hep, orthogonal'da öteleme çevirme yönündeyse değiştirir).
- Bilinen fark: dikdörtgen seçimde yazı kutusu çizilen harflerden, KiCad'inki yazı tipi ölçüsünden
  (üstten hizalı yazıda ~0,2 × boy yukarıdan başlar; boş yazı da küçük bir kutudur ve seçilir). Yalnız
  dikdörtgenin kenarı yazıya ~0,3 mm'den yakınsa fark eder.

## Bilinen eksikler

- Eagle (2026-11-30'dan beri main'de, ücretsiz, yalnız görüntüleme): bakır dökümleri doldurulmuyor (hava
  telleri görünür), ölçülendirmeler ve şema modülleri yok, `.lbr` açılmıyor, Eagle çerçeve
  sembolünün ızgarası çizilmiyor.

- KiCad 5 `.sch` (eski biçim) desteklenmiyor; şema KiCad 6–10.
- Şemadaki PNG ve JPEG resimler en çok 128 renge indirilerek çiziliyor (`ReadPicture`; JPEG okuyucu kendi kodumuz, `jpeg_image.cpp`,
  oracle `jpeg_check.py`: libjpeg ile bayt bayt aynı; 0.11.0'da yok, sonraki sürümde); yazı tipi KiCad'inkinden
  farklı (piksel farklarının çoğu bu). Karttaki (`.kicad_pcb`) resimler çizilmiyor.
- Şemada net sınıfı renkleri (`schematic_color`) uygulanmıyor. `kicad-embed://` çizim sayfaları "bulunamadı"
  sayılıyor, sayfa dosyası uygulamada düzenlenemiyor.
- Etiketlerdeki `${...}` değişkenleri net adlarında çözülmüyor.
- Tek `.kicad_sch` seçilirse yalnız o sayfa görünür (alt sayfalar için klasör açılmalı).
- `.kicad_dru`'dan iz genişliği / via çapı / delik, çift aralığı / bağlanmamış uzunluk, uzunluk / kayma /
  via sayısı kuralları uygulanıyor (uzunlukta ps birimi yok); clearance ve (çift kuralları dışında) B.
  koşulları uygulanmıyor (DRC notunda listelenir). KiCad'de son uyan kural kazanır: bir net sınıfında ya
  bütün netler arası ya da çift içi fark sınırı olur, ikisi birden olmaz.
- Kalemle çift çizme pad, via ya da pist uçlarına bağlanır, pistin ortasına bağlanmaz.
  Gerber'de eski (deprecated) görüntü komutları yok.
- Şemaya yeni sembol KiCad 8–10 dosyalarında (KiCad 7 sayfası önce KiCad 8+ ile bir kez kaydedilmeli);
  kullanıcının kendi `.kicad_sym` klasörü uygulamalarda henüz seçilemiyor.
- KiCad 11 (affine) kartlarına footprint yerleştirme yok; böyle bir kartta footprint'in içindeki
  ölçüler çevrilmez (KiCad 11'in onları nasıl yazdığı henüz bilinmiyor).
- KiCad birçok listede (via, bölge, footprint, effects, 3B model ...) çocuğun `(`'ını isteğe bağlı
  okur; Netloom bunu yalnız `teardrops` içinde yapar (`sexpr.cpp` `OpensImplicitList`; KiCad 10'un
  `RoyalBlue54L-Feather` demosundaki `(curved_edges no)filter_ratio 0.9)`, ctest `parse_teardrop_paren`).
