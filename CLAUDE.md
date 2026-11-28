# Netloom — Claude Code devir notu

Bu dosya Claude Code'a yeni oturumda bağlam verir (otomatik okunur). Son güncelleme: 2026-11-28,
sürüm 0.6.0, `main` = Faz 6 bitti, Faz 7 yarım (ayrı dallarda).

## Kullanıcı tercihleri (önce bunlar)

- İletişim **Türkçe**. Kod, yorumlar, commit mesajları ve arayüz kaynak metinleri **İngilizce**.
- Dosya değiştirirken **eksiksiz, yapıştırılabilir** dosya ver; parça parça yama verme.
- Önce **hataları listele**, sonra düzeltmeleri.
- Adım adım ilerle; abartılı övgü yok; iddiaları ölçüm/test/kaynakla destekle.
- Windows tarafındaki komutlar **PowerShell** ile (kullanıcının PC'si: Windows, kullanıcı `fatih`).
- Token tasarrufu için uygunsa alt ajan kullan, ama ajan çıktısını doğrulamadan "bitti" deme.
- API anahtarlarını sohbete yapıştırtma; yerel ortam değişkeni ya da repo sırrı olarak tutulur.

## Proje

Netloom (Seyhan Labs): iPad için KiCad PCB/şema görüntüleyici ve düzenleyici.
SwiftUI + Metal arayüz, kendi yazdığımız taşınabilir **C++17 çekirdek** (KiCad kodu kopyalanmaz —
GPL/çift lisans nedeniyle; davranışı anlamak için KiCad kaynağını okumak serbest).

- Repo: `github.com/HiTAF001/Kicad_IPAD`, dal `main`. Lisans GPL-3.0-or-later + Seyhan Labs çift lisans.
- Ayrıntılı mimari ve doğrulama sonuçları: `README.md` ("Mimari", "Çekirdeği bilgisayarda test etmek").
- Uygulama ikonu: Seyhan Labs işareti (`branding/seyhan-labs-mark.png`, lacivert zemin) —
  bundan sonra hep bu.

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
project.yml        XcodeGen tanımı (MARKETING_VERSION 0.6.0); Xcode projesi CI'da üretilir
```

## Derleme ve test

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build
ctest --test-dir build --output-on-failure          # load_samples, edit_undo_roundtrip, sch_edit_undo_roundtrip, sch_edit_nets, fab_gerber_roundtrip,
                                                    # sch2pcb_roundtrip, place_roundtrip
python3 tools/i18n/generate.py --check && python3 tools/i18n/generate.py && git diff --exit-code App/Localization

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
  ile karşılaştırır (son durum: master referanslarında 22/23, KiCad 7 ile 106/112; farklar README'de).
- `sch_edit_nets.py` — `kpcli schedit` op'larını uygular; kicad-cli netlisti önce/sonra aynı mı
  (`--expect-diff` ile farklı mı) ve düzenlenmiş dosyada kpcli netlisti KiCad'inkiyle aynı mı.
- `sch_drag_sweep.py` — her sayfadaki her sembolü 4 yönde sürükler; KiCad'e göre kopan bağlantı
  sayar (2026-11-08, KiCad 10: 500 drag, 0 kopan; düzeltme öncesi 484'ün 196'sı kopuyordu).
- `sch_compare.py` — şema çizimini `kicad-cli sch export svg` ile piksel maskesi olarak karşılaştırır.
- `drc_compare.py`, `drc_pairs.py`, `kicad_drc*.py`, `kicad_unconnected.py` — DRC / ratsnest.
- `fab_compare.py`, `gerber_roundtrip.py`, `gerbv_corpus.py` — üretim dosyaları ve Gerber okuyucu.
- `verify_edit.py`, `edit_sweep.py`, `route_test.py`, `route_viz.py`, `add_track_test.py` — düzenleme/rota.
- `place_check.py` — Faz 8: `kpcli newboard` + `edit outline/place` ile KiCad 10 kütüphanesinden rastgele
  footprint'ler (bölge/grup/metin kutulu olanlar dahil) 10 açıda yerleştirir; pcbnew'in kendi yerleştirmesiyle
  pad/alan/metin/çizim/bölge 1 nm'ye kadar karşılaştırır (2026-11-28: 417 footprint, 0 fark).
- `sch_pcb_update.py` — sch2pcb'yi KiCad 10'a karşı sınar: şema/kart düzenler, `kpcli sch2pcb` uygular,
  önce/sonra parity DRC + pcbnew ile pin/nitelik/alan karşılaştırır (KiCad'in python.exe'siyle çalıştır).
- `asan_corpus.sh` — tüm korpusu ASan derlemesiyle açar (son: 451 kart + 482 şema temiz).
- `apply_review.py` — tarayıcıda toplanan çeviri düzeltmelerini TSV'ye uygular.
Bulut oturumunda KiCad 7 (`kicad-cli`, `pcbnew` Python) ve KiCad deposu kurulmuştu; yerelde
gerekirse yeniden kur. Oracle sonuçları hep bir **referansa** (KiCad'in kendi çıktısı) dayanmalı.

## Kurallar

- C++ stili KiCad'e benzer: `aParam`, `m_member`, parantez içinde boşluk `f( x )`, 4 boşluk,
  her `if`/`for` sonrası boş satır. Sınıf/işlev başına kısa İngilizce açıklama.
- Yeni arayüz metni → `ui.tsv`; çekirdek metni (Tr("...")) → `core.tsv`. **10 dil** (tr, de, fr, es,
  it, fi, ru, ja, ko, zh-Hans) + İngilizce kaynak = 11. Ayırıcı ` ‖ `. Sonda boşluk olan anahtar
  olmaz (ör. `Tr("File") + ": "`). Yer tutucular `%@`, `%lld`, `{0}` her dilde aynı olmalı.
- Ağ adları KiCad gibi kaçışlı tutulur (`/` → `{slash}`); gösterirken `DisplayNetName` çözer.
- Şema "kartında": net indeksi = şema net indeksi + 1 (0 = yok), "footprint" = geçerli sayfanın
  sembolleri; seçim çizilen üçgenlerle (mesh bırakılmaz, `release_mesh` şemada atlanır).
- Commit mesajı İngilizce, kısa başlık + gövde. Push'tan önce ctest + `generate.py --check`.

## CI

`.github/workflows/build.yml`: Linux çekirdek testleri + çeviri kontrolü + önizlemeler; macOS'ta
imzasız IPA (`latest` ön sürümüne yüklenir); iPad simülatöründe 27 ekran görüntüsü
(`-NetloomOpenSample`, `-NetloomDemo`, `-NetloomPanel` argümanlarıyla; yeni ekran → `shoot` satırı ekle).
- Ekran görüntüleri `ci-screenshots` dalına force-push edilir: `git fetch origin +ci-screenshots:ci-screenshots`.
- `gh release` (GraphQL) bu ortamda engelliydi; REST kullan:
  `gh api -H "Accept: application/octet-stream" repos/HiTAF001/Kicad_IPAD/releases/assets/<id> > Netloom.ipa`
- Runner kuyruğu yüzünden iptal olan iş: `gh run rerun <id> --failed`.
- `translations.yml`: elle çalıştırılan DeepSeek çeviri incelemesi (`DEEPSEEK_API_KEY` sırrı **yok**, şu an çalışmaz).

## Durum

**main** (`83df3e2`): Faz 6 tamam — şema görüntüleyici, KiCad master kurallarıyla şema netleri,
seçim/vurgu/arama, alt sayfalar, proje modu (klasörde hem kart hem şema varsa geçiş; diğer görünüm
`ParkedView` olarak düzenlemeleriyle bekler). Son düzeltme: `decodeBase64` UB (UBSan buldu).

### Faz 7 — şema düzenleme + "Update PCB from Schematic" (YARIM)

Ajanlarla başlandı, kullanıcı ajanları yarıda kesti. İş üç WIP dalında (hepsi push'lu, hiçbiri
main'e alınmadı, hepsi derleniyor ve ctest geçiyor):

| Dal | Ne | Durum |
|---|---|---|
| `phase7-schedit` (temel `83df3e2`) | `sch_document.*`, `sch_edit.*` (~4200 satır): `kp_sch_doc_*` (çok dosyalı kayıpsız belge, tek undo), `kp_sch_edit_move/rotate/mirror/delete/set_field/set_label_text/add_wire/add_label/add_no_connect/add_junction/route`; `kpcli schedit <kök.kicad_sch> <çıkış-klasörü> ops...` (ops: move, drag, rotate, mirror, delete, field, labeltext, wire, label local/global/hier, junction, note, symbol, sheet, sheetpin, pin) | **Asıl aday.** move/rotate çalışıyor (move KiCad'deki M gibi bağlantıyı koparır — beklenen). 2026-11-08: drag hatası düzeltildi — sürüklenen noktada hareketsiz pin / güç sembolü / sayfa pini / bus girişi / tel ortası kalırsa oradan yeni yere tel eklenir (KiCad `getConnectedDragItems`); `main` birleştirildi; `sch_edit_undo_roundtrip` ve `sch_edit_nets` ctest'leri, `kpcli schedit ... save DIR` op'u, usage metni ve eksik 21 core.tsv satırı eklendi (`generate.py --check` bu dalda düşüyordu). Çıkış klasörüne yalnız değişen dosyalar yazılır; tümü için `--all`. |
| `phase7-schedit-alt` (temel `6fdcc48`) | İlk, daha küçük deneme (~1400 satır) + `tools/sch_edit_roundtrip.cmake` + core.tsv satırları | Yedek. Roundtrip testi ve çeviri satırları `phase7-schedit`'e taşınabilir; geri kalanı büyük olasılıkla atılır. |
| `phase7-sch2pcb` (temel `83df3e2`, main birleştirildi) | `sch_to_pcb.*`: `kp_sch_pcb_plan(şema, kart)` → değişiklik listesi, `kp_edit_update_from_schematic(...)`; `kpcli sch2pcb`; KiCad 10 kuralları: değer/referans/yol, alanlar, DNP/BOM/konum nitelikleri, pad netleri, pin işlevi/tipi, pistler/via'lar pad'leriyle birlikte (bağlantı adaları), ölü netlerdeki bölgeler, sembolsüz footprint'in yolu silinir | **Doğrulandı:** `tools/oracle/sch_pcb_update.py` (KiCad 10.0.4 pcbnew + parity DRC) 27/27 senaryo; ctest `sch2pcb_roundtrip`. Bilinçli fark: yol tutmazsa referansla eşleşir (KiCad'in Re-link seçeneği). 2026-11-28: eksik footprint kütüphaneden eklenir (`--fp-dir`, `kp_pcb_update_set_footprint`), oracle `--fp-dir` ile de 27/27 ve eksik-footprint senaryolarında KiCad parity 0. Açık: footprint değiştirme (kütüphane kimliği değişince), sayfa DNP bayrakları, alternatif pin tipi. |

Drag hatasını yeniden üretmek:
```sh
git switch phase7-schedit && cmake --build build
./build/kpcli netlist samples/pic_programmer.kicad_sch > /tmp/n0.txt
./build/kpcli schedit samples/pic_programmer.kicad_sch /tmp/se drag R2 2.54 0
cp samples/pic_sockets.kicad_sch /tmp/se/ && ./build/kpcli netlist /tmp/se/pic_programmer.kicad_sch | diff /tmp/n0.txt -
# beklenen: fark yok (drag bağlantıyı korumalı)
```

Faz 7 yapılacaklar (sırayla öneri):
1. `phase7-schedit`: ~~drag teli~~, ~~op başına netlist testi~~, ~~undo/redo bayt bayt~~,
   ~~kicad-cli netlist/ERC oracle (KiCad 10)~~ — 2026-11-08 yapıldı. Kalan: ASan/UBSan korpus
   taraması (Linux/macOS'ta; korpus yerelde yok).
2. ~~`phase7-sch2pcb`: KiCad ile karşılaştır~~ — bitti (27/27, yukarıdaki tablo); iki dal yerel
   `phase7` dalında birleştirildi (2026-11-28).
3. Uygulama: şema görünümünde düzenleme modu (taşı/döndür/sil/alan), Pencil ile tel çizme,
   etiket ekleme; proje modunda "Update PCB" düğmesi + değişiklik önizleme sayfası; şema
   dosyalarını klasöre geri kaydetme (`kp_sch_doc_file_text` + `file_modified`).
4. Çeviriler (10 dil), CI ekran görüntüleri (28+), README Faz 7 bölümü, sürüm 0.7.0.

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

## Bilinen eksikler

- KiCad 5 `.sch` (eski biçim) desteklenmiyor; şema KiCad 6–10.
- Şemadaki resimler yer tutucu olarak çiziliyor; yazı tipi KiCad'inkinden farklı (piksel farklarının çoğu bu).
- Etiketlerdeki `${...}` değişkenleri net adlarında çözülmüyor.
- Tek `.kicad_sch` seçilirse yalnız o sayfa görünür (alt sayfalar için klasör açılmalı).
- `.kicad_dru` özel DRC kuralları yok; Gerber'de eski (deprecated) görüntü komutları yok.
- Şema şu an yalnız görüntüleme (Faz 7 bitene kadar).
- Faz 8 çekirdeği yerelde bitti (2026-11-28, `place.*`): `kp_doc_create_new_board` (KiCad 10 boş kart),
  `kp_edit_add_outline` (Edge.Cuts dikdörtgen/çokgen), `kp_edit_add_footprint` (.kicad_mod → kart footprint'i,
  KiCad 8–10 kartları), `kp_footprint_preview`, `kp_fp_lib_table_*`; kpcli `newboard`, `edit outline/place`,
  `sch2pcb --fp-dir`. Yok: arka yüze yerleştirme (flip), footprint değiştirme, KiCad 11 (affine) kartları.
  Uygulama ekranları (yeni kart, kenar çizme, kütüphane tarayıcı, yerleştirme) yazılmadı — CI gerekir.
