# AAText

Antialiased TrueType text for AmigaOS 3.2 on RTG screens.

![AAText on AmigaOS 3.2.3: Workbench, Shell, TextEdit, MUI and ReAction programs with antialiased Arial and DejaVu Sans Mono](docs/screenshots/workbench.png)

*AmigaOS 3.2.3 on PiStorm (Emu68), Picasso96, 1920×1080: Workbench, Shell,
TextEdit, MUI Preferences and LumiPass, all with antialiased TrueType text.*

AAText makes Workbench and applications draw TrueType fonts smoothly: icon
labels, menus, window and screen titles, Shell windows, GadTools, ReAction
and MUI programs — everything that draws text through `graphics.library`.

- **Zero configuration.** Every TrueType or OpenType (CFF) font installed with a font manager
  (a `.otag` file next to the `.font` file) is detected automatically and
  drawn antialiased in every size, using the code page from its `.otag` file.
- **No replaced libraries.** AAText patches `Text()`, and optionally
  `TextLength()`, `TextExtent()` and `TextFit()`, at run time and removes the
  patches cleanly when it quits.
- **Safe metrics by default.** Letters keep the cells of the system's bitmap
  font, so no window layout changes. Optional real metrics mode (`real on`)
  uses the TrueType widths and pair kerning and keeps all measuring functions
  consistent.
- **Preferences program.** AATextPrefs (English and Turkish) changes gamma,
  hinting, the program blacklist and the other settings with a live preview:
  a running AAText takes every change at once.

  ![AATextPrefs: gamma, hinting, real widths and kerning with a live preview](docs/screenshots/aatextprefs.png)

- **Font diagnostics.** AATextManager checks the `.otag` files in `FONTS:` and the
  font files they name, finds fonts whose `.otag` points to a moved or missing
  file (e.g. after the boot volume was renamed) and can fix them, keeping a
  backup.

  ![AATextManager Diagnostics: every .otag in FONTS: with its font file and status](docs/screenshots/diagnostics.png)

- **Font installer.** AATextManager installs TrueType and OpenType fonts like
  FTManager, but writes the code page of a character set into the `.otag` (so
  Turkish and other letters work without `ENV:ftcodepage`) and names the font
  file without a volume name. It also repairs installed fonts: moved file, no
  code page, engine `aatext` (fonts installed before 2.15) -> `freetype2`.
  Selecting a font shows a preview in several sizes before it is installed.
  Window and Shell, English and Turkish; uses `freetype2.library` 2.15
  (included: AAText's FreeType 2.15.0 library, called `aatext.library`
  before; it replaces freetype2.library 1.x, which the installer keeps as
  `LIBS:freetype2.library.bak`).

  ![AATextManager: fonts to install, one line per face of a .ttc, with a preview of the selected font](docs/screenshots/aatextmanager.png)

- Bitmap fonts and palette (AGA) screens are left untouched.

*Türkçe açıklama aşağıda.*

## Requirements

- AmigaOS 3.2 or newer, 68020 or better
- RTG with `cybergraphics.library` (e.g. Picasso96)
- TrueType or OpenType fonts installed with `.otag` files (ttf.library, or
  freetype2.library + FTManager)

Tested on AmigaOS 3.2.3 with WinUAE (UAEGFX) and PiStorm (Emu68).

## Changes in 0.57

- **The blacklist covers a program's windows.** Text that Intuition draws
  into a blacklisted program's windows for it (a checkbox label redrawn
  when it is clicked) was still antialiased over the program's own plain
  text and looked doubled. Now AAText leaves everything in such windows
  alone.
- **Text drawn again over itself no longer gets bolder.** Long labels in a
  big screen font were blended twice when a program drew them a second
  time. Underscored letters in labels (Intuition draws the label, then
  the letter again, underlined, on top) were darker than the others. Text
  drawn over AAText's own text now gives the union of both, as bitmap
  text does. Seen in ShapeShifter's settings.

## Changes in 0.56

- **Fallback font.** A new setting (`fallback <file>`, AATextPrefs:
  Advanced) names a TrueType file for the characters a font does not
  have, e.g. Turkish letters in a decorative font. They are drawn from it
  at a matching size instead of a box. With the bitmap font's widths only
  characters that fit their cell are taken, so layouts stay as they are.
- **AATextManager checks the font format.** Web fonts (WOFF, WOFF2) and
  fonts with bitmap sizes only are not installed, each with its own
  message. After installing, it lists the characters of the chosen code
  page the font lacks and tells whether the fallback font draws them or
  they show as boxes (in the window and from the Shell).
- **AATextPrefs: "Edit > For Slow CPUs (68020/030)".** Subpixel off, the
  bitmap fonts' widths, no kerning, light hinting, 512 KB glyph cache.
  Measured on a 14 MHz 68020 (WinUAE without JIT): text drawn 20-30%
  faster (one line of Calibri 14: 44.5 ms instead of 58 ms), almost all
  of it from subpixel off.
- `AAText STATUS` shows the permanent patch stub: its address and how
  many of the four vectors still point at it.

## Changes in 0.55

- **Quitting no longer races with programs that are drawing text.**
  The four graphics.library functions are now patched only once per
  boot, through a small permanent stub (about 400 bytes, public
  semaphore `AAText.patch`). QUIT switches the stub to pass-through and
  waits until no task is inside AAText's code; the stub itself stays in
  memory until the next reboot, and a restarted AAText switches it back
  on. The vectors are never restored, so there is no window any more in
  which a task could jump into code that was just freed.
- AAText can now always be quit, also when another program patched the
  same functions after it (before, it stayed in "pass-through mode").
- Tested: 90 quit/start cycles on WinUAE and 30 on the A1200
  (PiStorm/Emu68), each under continuous `Text()` load from two other
  programs; AAText 0.54 also runs on top of the stub.

## Changes in 0.54

- **Better names under "Install under another name".** A long font name
  was cut to 22 characters before the number was added ("Courier New Bold
  Itali 2", "TimesNewRoman Bold Ita 2"). Now all 25 characters are used,
  and a name that is still too long loses its spaces first: "Courier New
  Bold Italic 2", "TimesNewRomanBoldItalic 2".
- The licence text of the Microsoft fonts is deleted from `T:AATextFonts`
  at the end, like the installers.
- Tested: all 30 Microsoft core fonts downloaded and installed in one go
  on WinUAE; every one opens and draws.

## Changes in 0.53

- **Install a font under another name.** AATextManager's "Replace fonts of
  the same name" checkbox became a choice, "If the name is taken": skip the
  font, replace it (old files kept as .bak), or install it under another
  name ("Arial 2", its file as `arial_2.ttf` if another `arial.ttf` is
  there). It applies to the Install and the Download tab; from the Shell
  `NEWNAME`.
- **Faster Microsoft fonts.** AATextManager unpacks a Microsoft installer
  once for all of its fonts (Arial's four styles), not once per font.
- **Installer:** Install-AAText 1.3 suggests the 68020/030/040 build on
  WinUAE, also when it emulates a 68060 (the 68060 build is meant for a
  real one).

## Changes in 0.52

- **Fix: Install-AAText crashed** (Software Failure 80000004) when it
  compared the versions of freetype2.library or harfbuzz.library: its
  helper `CompareVersion` kept a 4 KB buffer on the stack, and the
  Installer gives a command only 4 KB. This affected the 0.49 to 0.51
  packages; please use 0.52 to install or update.
- **More character sets.** AAText, AATextPrefs and AATextManager also know
  the 8-bit sets of `LIBS:Charsets` and `LOCALE:Charsets`, where
  codesets.library keeps its tables: windows-1251 to windows-1258,
  ISO-8859-7 (Greek), ISO-8859-10, IBM866, Amiga-1251 and others, e.g.
  `charset windows-1253` in the settings. They are listed after the
  built-in sets. Hebrew and Arabic letters are drawn one by one from left
  to right, without joining.

## Changes in 0.51

- **harfbuzz.library comes with AAText.** The package carries
  `harfbuzz.library` 15.1.0.3 (HarfBuzz OpenType text shaping) in `Libs/`
  for programs that use it; AAText itself does not need it. Install-AAText
  offers it as a part (on by default), copies it only over an older one
  (the whole version is compared, as for freetype2.library) and leaves it
  on "Remove". Its SDK and tools stay in `harfbuzz.lha`.

## Changes in 0.50

- **Download more fonts.** AATextManager's Download tab has a "Source":
  Google Fonts as before, **Web fonts** (DejaVu, Liberation with the widths
  of Arial/Times/Courier, Microsoft's Selawik, Wine's Tahoma), downloaded
  from their own projects, and **Microsoft core fonts** (Arial, Times New
  Roman, Courier New, Verdana, Georgia, Trebuchet MS, Comic Sans MS, Impact,
  ...): Microsoft's original installers from SourceForge, shown with
  Microsoft's licence to accept first. AATextManager unpacks .zip, .tar.gz
  and the installers' LZX cabinets itself.
- **Full font names.** Fonts are installed as Font prefs shows them:
  "Ubuntu Bold" instead of "ubuntubold". The Repair tab can rename fonts
  installed before ("Give fonts their full names"; programs that use a font
  by its old name need it chosen again).
- **Font previews** start with the font's name, drawn in the font.
- **Fixes:** with real metrics, button labels lost their last letter
  ("Load lis", "Add fonts.."); fonts skipped because their name is taken are
  named in a requester; Repair no longer lists a "fixed width" repair that
  changes nothing; the previews ignore 1 bit bitmaps inside fonts (Wine
  Tahoma came out garbled).

## Changes in 0.49

- **Colour emoji fonts are left alone.** Emoji fonts (Noto Color Emoji,
  OpenMoji, Twemoji Mozilla) have no letters to draw text with. AAText now
  leaves them to the system instead of drawing garbage, and AATextManager
  does not install them as Amiga fonts ("a colour emoji font"). Programs
  that use freetype2.library directly can still draw them.
- **New freetype2.library 2.15.0.x.** Built cleanly with the current
  compiler, with PNG colour emoji for programs
  (CBDT/sbix, libpng and zlib; their licences are in the archive). Its
  font engine now refuses colour emoji fonts instead of giving glyphs of
  the wrong size. Version strings are 2.15.0.<build>.
- **Installer:** Install-AAText compares the whole version number of
  freetype2.library (2.15 < 2.15.0.5 < 2.15.0.8), so an update replaces an
  older build and never replaces a newer one with an older one.

## Changes in 0.48

- **Faster background reading where it helps.** For JAM1 text AAText reads
  the pixels under the string before blending. It can now read them straight
  from the screen memory instead of through `ReadPixelArray()`; new setting
  `directread auto|on|off`, also "Read screen" on the Advanced page of
  AATextPrefs (default `auto`: the first string on each pixel format is read
  both ways; direct reading is used only if it is at least 10% faster). On
  WinUAE `ReadPixelArray()` stays faster and is kept. 15, 16, 24 and 32 bit
  screens.

## Changes in 0.47

- **Subpixel positioning.** In real metrics mode with subpixel (ClearType)
  on, letters are placed at thirds of a pixel: even spacing, and lines are
  as wide as the font says. `TextLength()`, `TextExtent()` and `TextFit()`
  measure the same way.
- **Real bold and italic.** Bold and italic text is drawn with the font
  family's own files (Verdana bold with `verdanab.ttf`) instead of smeared
  or slanted letters (`realstyles on`, the default; AATextPrefs: Appearance).
- The LCD filter default is now `default` (was `light`).
- **The libraries in their own archives** (also on Aminet, `util/libs`):
  - `freetype2.lha`: `freetype2.library` 2.15 with an SDK document, examples
    and `ft2color`, which draws colour emoji from COLR fonts (e.g. Twemoji
    Mozilla).
  - `harfbuzz.lha`: `harfbuzz.library` 15.1 with an SDK document, examples
    and tools.

## Changes in 0.46

Built on FreeType 2.15.0; the new harfbuzz.library (separate archive) on
HarfBuzz 15.1.0.

- **`aatext.library` is no longer used.** AAText's FreeType library is now
  `freetype2.library` 2.15 (FreeType 2.15.0), with the same function order and
  `.otag` tags as `freetype2.library` 1.x, so fonts installed with FTManager
  and programs written for 1.x keep working. Fonts installed with
  AATextManager before (engine `aatext`) are switched to `freetype2` by
  AATextManager's Repair tab; after that `LIBS:aatext.library` can be deleted.
- **The old library is kept automatically.** `Install-AAText` copies an
  older `LIBS:freetype2.library` (1.x) to `LIBS:freetype2.library.bak`
  before it installs the new one; to go back, copy it back.
- Kerning from the GPOS table also in `freetype2.library`'s font engine.
- ClearType (subpixel): hinting for LCD output, new `lcdfilter` setting
  (AATextPrefs), and the installer asks about ClearType on a first
  installation.
- Faster drawing: ClearType blending and bold text (on the A1200 with
  PiStorm: lines +13%, bold +65%), and RGBA buffers, which Picasso96 writes
  about three times faster on WinUAE.
- New `harfbuzz.library` (HarfBuzz 15.1.0 text shaping as a shared library,
  `hblib/`), in its own archive (now `harfbuzz.lha`).

## Download and installation

Binary releases are on Aminet (`util/wb/AAText.lha`) and on the
[Releases](https://github.com/Sdursun/AAText/releases) page. Unpack the archive and
double-click `Install-AAText` (the OS 3.2 Installer): it installs everything,
adds AAText to `S:User-Startup` and can remove it again. By hand: copy `AAText` to
`C:` and add `Run >NIL: C:AAText` to `S:Startup-Sequence`, after the monitor
drivers are loaded and before `LoadWB` (not to `WBStartup`: AAText must run
before Workbench opens its windows), then reboot; copy `AATextPrefs` (and its icon) to `SYS:Prefs`
if you want the preferences program, and `AATextManager` (and its icon) to
`SYS:System` and `Libs/freetype2.library` to `LIBS:` for the font installer
(keep an old `LIBS:freetype2.library` 1.x as `freetype2.library.bak`). The full user guide is in
[docs/AAText_EN.txt](docs/AAText_EN.txt) (Turkish:
[docs/AAText_TR.txt](docs/AAText_TR.txt)); all settings are described in
[docs/AAText.prefs.example](docs/AAText.prefs.example).

## Building

AAText is cross-compiled with [bebbo's amiga-gcc](https://codeberg.org/bebbo/amiga-gcc)
in Docker; on Windows the scripts are PowerShell.

```sh
sh tools/fetch-freetype.sh      # FreeType 2.15.0 into third_party/ (sha256 checked)
sh tools/fetch-amissl.sh        # AmiSSL 5 SDK headers (AATextManager update check)
sh tools/fetch-libpng.sh        # libpng and zlib (AATextManager unpacks web fonts)
.\build.ps1                     # build/68020/AAText
.\build.ps1 DEBUG=1             # build/68020-debug/AAText (serial kprintf output)
.\build.ps1 CPU=68060           # build/68060/AAText
.\build.ps1 USE_AATEXTLIB=1     # build/68020-lib/AAText: FreeType from freetype2.library
                                # (experimental, ~43 KB; needs LIBS:freetype2.library 2+)
.\build.ps1 gui                 # build/68020/AATextPrefs
.\build.ps1 manager             # build/68020/AATextManager (needs freetype2.library 2+ to run)
.\build.ps1 catalogs icons      # Turkish catalog and GlowIcon (build/catalogs, build/icons)
.\build.ps1 dist                # build/dist/AAText.lha + AAText.readme
```

On Linux or macOS, run `make` inside the container directly:

```sh
docker run --rm -v "$PWD:/src" -w /src ghcr.io/rondoval/amiga-build-container make
```

### Tests

The glyph, `.otag`, metrics and cache code is pure enough to run under the
[vamos](https://github.com/cnvogelg/amitools) AmigaOS emulator:

```sh
sh tools/fetch-testfonts.sh     # DejaVu fonts for tests/test.prefs
.\test.ps1 Ag                   # builds tools/vamos image on first use
.\test.ps1 -All                 # every test mode, with the settings file each needs
```

See `tests/fttest.c` for the test modes (`metrics`, `stress`, `auto`,
`otag`, `baseline`, `capsize`) and `tests/run-all.sh` for how each is run.

### Source overview

| File | Purpose |
|---|---|
| `src/main.c` | startup, arguments, helper loop that loads fonts |
| `src/patch.c`, `src/stub.s` | `SetFunction()` patches, safe removal, reentrancy guard |
| `src/render.c` | decides per `Text()` call; antialiased read-modify-write drawing, 1 bit fallback |
| `src/glyphs.c` | FreeType faces, automatic detection, LRU glyph cache, private render stack |
| `src/metrics.c` | `TextLength`/`TextExtent`/`TextFit` for real metrics mode |
| `src/otag.c` | `.otag` file parser |
| `src/prefs.c` | settings file parser |
| `src/aamsg.h`, `src/aaclient.c` | message port interface of a running AAText (RELOAD, APPLY, STATUS) |
| `src/prefswrite.c` | writes the settings file, keeping comments and font mappings |
| `src/prefsgui/` | AATextPrefs (ReAction); strings in `strings.h`, Turkish in `catalogs/turkish.ct` |
| `src/manager/` | AATextManager (window and Shell); Turkish in `catalogs/manager-turkish.ct` |
| `src/otagfile.c`, `src/fontinfo.c`, `src/fontinstall.c`, `src/fontscan.c` | `.otag` writer, font information, installing, diagnostics and repair |
| `tools/mkcatalog.pl`, `tools/mkicon.py` | locale catalog and GlowIcon builders (`icons/` holds the icon art) |
| `src/ft/` | minimal FreeType configuration and exec memory pool allocator |

## License

AAText is released under the [MIT License](LICENSE): you may use it for any
purpose, commercial or not, as long as the copyright notice (attribution to
the author) is kept.

Exceptions and third-party code:

- `src/metrics.c` is derived from AROS (`rom/graphics/textextent.c`,
  `textfit.c`), Copyright © 1995-2026 The AROS Development Team, and is
  distributed under the [AROS Public License 1.1](LICENSE.APL). Its header
  lists the changes made.
- Binary releases contain FreeType 2.15.0. This software is based in part
  on the work of the FreeType Team. Portions of this software are copyright
  © 2026 The FreeType Project (https://freetype.org). All rights reserved.
  FreeType itself is not part of this repository; `tools/fetch-freetype.sh`
  downloads the unmodified release.
- Binary releases also contain `harfbuzz.library` (HarfBuzz 15.1.0, "Old
  MIT" licence; its Universal Shaping Engine tables MIT, Microsoft), for
  programs that use it; `tools/fetch-harfbuzz.sh` downloads HarfBuzz.

---

## Türkçe

AAText, AmigaOS 3.2'de RTG ekranlarda TrueType fontların yumuşatılmış
(antialiased) çizilmesini sağlar: ikon etiketleri, menüler, pencere ve ekran
başlıkları, Shell pencereleri, GadTools, ReAction ve MUI programları.

- **Ayar gerektirmez.** Sistemde kurulu her TrueType font `.otag` dosyasından
  otomatik bulunur ve her boyutta, doğru kod sayfasıyla (Türkçe dahil) çizilir.
- **Hiçbir kütüphanenin yerine geçmez.** Çalışırken `graphics.library`
  fonksiyonlarını yamalar, kapatıldığında temizce kaldırır.
- **Ayar programı.** AATextPrefs (Türkçe ve İngilizce) gamma, hinting, kara
  liste ve diğer ayarları canlı önizlemeyle değiştirir; çalışan AAText her
  değişikliği hemen uygular.

  ![AATextPrefs: gamma, hinting, gerçek genişlikler ve kerning, canlı önizlemeyle](docs/screenshots/aatextprefs.png)

- **Font tanılama.** AATextManager, `FONTS:` içindeki `.otag` dosyalarını ve
  gösterdikleri font dosyalarını denetler; `.otag`'ı yeri değişmiş ya da eksik
  bir dosyayı gösteren fontları (ör. açılış diski yeniden adlandırıldıktan
  sonra) bulur ve yedek alarak düzeltebilir.

  ![AATextManager Tanılama: FONTS: içindeki her .otag, font dosyası ve durumuyla](docs/screenshots/diagnostics.png)

- **Font kurucu.** AATextManager, TrueType ve OpenType fontları FTManager gibi
  kurar, ama `.otag`'a bir karakter setinin kod sayfasını yazar (Türkçe ve
  diğer harfler `ENV:ftcodepage` olmadan çalışır) ve font dosyasını disk adı
  olmadan gösterir. Kurulu fontları da onarır: taşınmış dosya, kod sayfası
  yok, motor `aatext` (2.15'ten önce kurulan fontlar) -> `freetype2`. Seçilen
  font, kurulmadan önce birkaç boyutta önizlenir. Pencere ve Shell, Türkçe ve
  İngilizce; `freetype2.library` 2.15 kullanır (pakette var: AAText'in FreeType
  2.15.0 kütüphanesi, önceki adı `aatext.library`; freetype2.library 1.x'in
  yerine geçer, kurulum programı eskisini `LIBS:freetype2.library.bak` olarak
  saklar).

  ![AATextManager: kurulacak fontlar, bir .ttc'nin her yüzü ayrı satır, seçilen fontun önizlemesiyle](docs/screenshots/aatextmanager.png)

- Bitmap fontlara ve paletli (AGA) ekranlara dokunmaz.

**0.57'deki değişiklikler:**

- **Kara liste programın pencerelerini kapsar.** Intuition'ın kara
  listedeki bir programın pencerelerine onun için çizdiği yazılar
  (tıklanınca yeniden çizilen bir onay kutusu etiketi) programın kendi
  düz yazısının üstüne yumuşatılarak çiziliyor, çift görünüyordu. Artık
  AAText böyle pencerelere hiç dokunmaz.
- **Kendi üstüne yeniden çizilen yazı kalınlaşmıyor.** Büyük ekran
  fontunda uzun etiketler, program onları ikinci kez çizince iki kez
  karıştırılıyordu. Etiketlerdeki altı çizili harfler (Intuition etiketi
  çizer, sonra harfi altı çizili olarak bir kez daha üstüne çizer)
  ötekilerden koyuydu. AAText'in kendi yazısının üstüne çizilen yazı
  artık, bitmap yazıda olduğu gibi, ikisinin birleşimini verir.
  ShapeShifter'ın ayarlarında görüldü.

**0.56'daki değişiklikler:**

- **Yedek font.** Yeni bir ayar (`fallback <dosya>`, AATextPrefs:
  Gelişmiş), bir fontta olmayan karakterler için bir TrueType dosyası
  belirler, ör. süslü bir fontta Türkçe harfler. Bu karakterler kutu
  yerine o dosyadan, fonta uygun boyutta çizilir. Bitmap fontun
  genişlikleriyle sadece hücresine sığanlar alınır, düzenler bozulmaz.
- **AATextManager font biçimini denetler.** Web fontları (WOFF, WOFF2) ve
  sadece bitmap boyutları olan fontlar kurulmaz, her biri kendi
  mesajıyla. Kurulumdan sonra seçilen kod sayfasından fontta olmayan
  karakterleri listeler ve bunların yedek fonttan mı çizileceğini yoksa
  kutu olarak mı görüneceğini söyler (pencerede ve Shell'den).
- **AATextPrefs: "Düzen > Yavaş işlemci için (68020/030)".** Alt piksel
  kapalı, bitmap fontun genişlikleri, kerning yok, hafif hinting, 512 KB
  harf önbelleği. 14 MHz 68020'de (JIT'siz WinUAE) ölçüldü: yazı
  %20-30 daha hızlı çizilir (bir satır Calibri 14: 58 yerine 44,5 ms),
  neredeyse tamamı alt pikselin kapanmasından.
- `AAText STATUS` kalıcı yama ara kodunu gösterir: adresini ve dört
  vektörden kaçının hâlâ onu gösterdiğini.

**0.55'teki değişiklikler:**

- **Kapatma artık yazı çizen programlarla yarışmıyor.** graphics.library'nin
  dört fonksiyonu artık her açılışta yalnızca bir kez, küçük ve kalıcı
  bir ara kod üzerinden yamalanıyor (yaklaşık 400 bayt, genel semafor
  `AAText.patch`). QUIT ara kodu geçiş moduna alır ve AAText'in kodunda
  hiçbir görev kalmayana kadar bekler; ara kod bir sonraki açılışa
  kadar bellekte kalır, yeniden başlatılan AAText onu tekrar açar.
  Vektörler hiç geri yüklenmediği için bir görevin az önce silinmiş
  koda atlayabileceği bir an artık yok.
- AAText'ten sonra başka bir program aynı fonksiyonları yamalamış olsa
  da AAText artık her zaman kapatılabilir (önceden "pass-through"
  modunda kalıyordu).
- Denendi: WinUAE'de 90, A1200'de (PiStorm/Emu68) 30 kapat/başlat;
  her birinde iki program sürekli `Text()` çağırıyordu. AAText 0.54
  de ara kodun üstünde çalışıyor.

**0.54'teki değişiklikler:**

- **"Başka adla kur"da daha iyi adlar.** Uzun bir font adı, numara
  eklenmeden önce 22 karaktere kesiliyordu ("Courier New Bold Itali 2",
  "TimesNewRoman Bold Ita 2"). Artık 25 karakterin tamamı kullanılır; ad
  yine sığmazsa önce boşlukları kalkar: "Courier New Bold Italic 2",
  "TimesNewRomanBoldItalic 2".
- Microsoft fontlarının lisans metni de, kurulum dosyaları gibi, sonunda
  `T:AATextFonts`'tan silinir.
- Denendi: 30 Microsoft fontunun hepsi WinUAE'de tek seferde indirilip
  kuruldu; her biri açılıyor ve çiziliyor.

**0.53'teki değişiklikler:**

- **Fontu başka bir adla kurma.** AATextManager'daki "Aynı adlı fontların
  yerine yaz" kutusu bir seçime dönüştü, "Ad doluysa": fontu atla, yerine
  yaz (eski dosyalar .bak olarak saklanır) ya da başka bir adla kur
  ("Arial 2"; başka bir `arial.ttf` varsa dosyası `arial_2.ttf` olur). Kur
  ve İndir sekmeleri için geçerlidir; Shell'den `NEWNAME`.
- **Microsoft fontları daha hızlı.** AATextManager bir Microsoft kurulum
  dosyasını her font için değil, bütün fontları için bir kez açar
  (Arial'ın dört stili).
- **Kurulum:** Install-AAText 1.3, WinUAE 68060 taklit etse de orada
  68020/030/040 sürümünü önerir (68060 sürümü gerçek 68060 içindir).

**0.52'deki değişiklikler:**

- **Düzeltme: Install-AAText çöküyordu** (Software Failure 80000004):
  freetype2.library ya da harfbuzz.library sürümlerini karşılaştırırken
  yardımcısı `CompareVersion` yığında 4 KB'lık bir tampon tutuyordu,
  Installer ise bir komuta yalnızca 4 KB yığın verir. 0.49-0.51 paketleri
  bundan etkilenir; kurmak ya da güncellemek için 0.52'yi kullanın.
- **Daha çok karakter seti.** AAText, AATextPrefs ve AATextManager,
  codesets.library'nin tablolarını tuttuğu `LIBS:Charsets` ve
  `LOCALE:Charsets` içindeki 8 bitlik setleri de tanır: windows-1251'den
  windows-1258'e, ISO-8859-7 (Yunanca), ISO-8859-10, IBM866, Amiga-1251
  ve diğerleri, ör. ayarlarda `charset windows-1253`. Yerleşik setlerden
  sonra listelenirler. İbranice ve Arapça harfler tek tek, soldan sağa ve
  birleşmeden çizilir.

**0.51'deki değişiklikler:**

- **harfbuzz.library AAText'le birlikte gelir.** Pakette, onu kullanan
  programlar için `Libs/` altında `harfbuzz.library` 15.1.0.3 (HarfBuzz
  OpenType yazı biçimlendirme) var; AAText'in kendisi kullanmaz.
  Install-AAText onu bir parça olarak sunar (varsayılan açık), yalnızca
  daha eskisinin üzerine kopyalar (freetype2.library gibi sürüm tam
  numarasıyla karşılaştırılır) ve "Kaldır"da ona dokunmaz. SDK'sı ve
  araçları `harfbuzz.lha`'da kalır.

**0.50'deki değişiklikler:**

- **Daha çok font indirme.** AATextManager'ın İndir sekmesinde bir "Kaynak"
  var: önceki gibi Google Fonts, kendi projelerinden indirilen **Web
  fontları** (DejaVu, Arial/Times/Courier genişliğinde Liberation,
  Microsoft'un Selawik'i, Wine'ın Tahoma'sı) ve **Microsoft temel fontları**
  (Arial, Times New Roman, Courier New, Verdana, Georgia, Trebuchet MS,
  Comic Sans MS, Impact, ...): Microsoft'un SourceForge'daki asıl kurulum
  dosyaları, önce kabul edilecek Microsoft lisansıyla. AATextManager .zip,
  .tar.gz ve kurulum dosyalarındaki LZX cabinet'leri kendisi açar.
- **Tam font adları.** Fontlar Font tercihlerinde göründükleri adla kurulur:
  "ubuntubold" yerine "Ubuntu Bold". Onar sekmesi önceden kurulanları
  yeniden adlandırabilir ("Fontlara tam adlarını ver"; bir fontu eski adıyla
  kullanan programlarda font yeniden seçilmelidir).
- **Font önizlemeleri** fontun kendisiyle yazılmış adıyla başlar.
- **Düzeltmeler:** gerçek ölçü kipinde düğme yazılarının son harfi
  kayboluyordu ("Load lis", "Add fonts.."); adı dolu olduğu için kurulmayan
  fontlar bir pencerede adıyla bildirilir; Onar sekmesi hiçbir şey
  değiştirmeyen "sabit genişlik" onarımını artık listelemez; önizlemeler
  fontların içindeki 1 bitlik bitmapleri yok sayar (Wine Tahoma bozuk
  çıkıyordu).

**0.49'daki değişiklikler:**

- **Renkli emoji fontlarına dokunulmaz.** Emoji fontlarında (Noto Color
  Emoji, OpenMoji, Twemoji Mozilla) yazı yazacak harf yoktur. AAText artık
  bunları çöp çizmek yerine sisteme bırakır, AATextManager da bunları Amiga
  fontu olarak kurmaz ("renkli bir emoji fontu"). freetype2.library'yi
  doğrudan kullanan programlar onları yine çizebilir.
- **Yeni freetype2.library 2.15.0.x.** Güncel derleyiciyle temiz derlendi;
  programlar için PNG renkli emoji desteği var (CBDT/sbix, libpng ve zlib;
  lisansları arşivde). Font motoru artık renkli
  emoji fontlarını yanlış boyutta glif vermek yerine reddeder. Sürüm
  yazıları 2.15.0.<derleme> biçimindedir.
- **Kurulum:** Install-AAText freetype2.library'nin sürümünü tam numarasıyla
  karşılaştırır (2.15 < 2.15.0.5 < 2.15.0.8): güncelleme eski derlemeyi
  değiştirir, yenisinin üzerine asla eskisini kurmaz.

**0.48'deki değişiklikler:**

- **Gerektiğinde daha hızlı arka plan okuma.** AAText JAM1 yazıyı
  karıştırmadan önce altındaki pikselleri okur. Artık bunları
  `ReadPixelArray()` yerine doğrudan ekran belleğinden okuyabilir; yeni ayar
  `directread auto|on|off`, AATextPrefs'in Gelişmiş sekmesinde "Ekranı okuma"
  (varsayılan `auto`: her piksel formatındaki ilk yazı iki yoldan da okunur;
  doğrudan okuma yalnızca en az %10 hızlıysa kullanılır). WinUAE'de
  `ReadPixelArray()` daha hızlı kalır ve o seçilir. 15, 16, 24 ve 32 bit
  ekranlar.

**0.46'daki değişiklikler:** FreeType 2.15.0 üzerine kurulu; yeni
harfbuzz.library (ayrı arşiv) HarfBuzz 15.1.0'a dayanır.

- **`aatext.library` artık kullanılmıyor.** AAText'in FreeType kütüphanesi
  artık `freetype2.library` 2.15 (FreeType 2.15.0). Fonksiyon sırası ve `.otag`
  etiketleri `freetype2.library` 1.x ile aynı; FTManager ile kurulmuş fontlar
  ve 1.x için yazılmış programlar çalışmaya devam eder. Daha önce
  AATextManager ile kurulmuş fontların (`aatext` motoru) motorunu
  AATextManager'ın Onar sekmesi `freetype2` yapar; ondan sonra
  `LIBS:aatext.library` silinebilir.
- **Eski kütüphane otomatik yedeklenir.** `Install-AAText`, yenisini kurmadan
  önce eski `LIBS:freetype2.library` (1.x) dosyasını
  `LIBS:freetype2.library.bak` olarak saklar; geri dönmek için onu geri
  kopyalayın.
- `freetype2.library`'nin font motorunda da GPOS tablosundan kerning.
- ClearType (alt piksel): LCD'ye uygun hinting, yeni `lcdfilter` ayarı
  (AATextPrefs), kurulum programı ilk kurulumda ClearType'ı sorar.
- Daha hızlı çizim: ClearType karıştırması ve kalın yazı (PiStorm'lu A1200'de
  satırlar +%13, kalın yazı +%65) ve Picasso96'nın WinUAE'de yaklaşık üç kat
  hızlı yazdığı RGBA tamponlar.
- Yeni `harfbuzz.library` (HarfBuzz 15.1.0 yazı şekillendirme, paylaşımlı
  kütüphane olarak, `hblib/`), kendi arşivinde: `harfbuzz.lha`.

**Kurulum:** Arşivi açıp `Install-AAText`'e çift tıklayın (OS 3.2 Installer):
her şeyi kurar, AAText'i `S:User-Startup`'a ekler ve yeniden kaldırabilir.
Elle kurulum: `AAText` dosyasını `C:` içine kopyalayın,
`S:Startup-Sequence` dosyasına monitör sürücüleri yüklendikten sonra ve
`LoadWB`'den önce `Run >NIL: C:AAText` satırını ekleyin (`WBStartup`'a değil:
AAText, Workbench pencerelerini açmadan önce çalışıyor olmalı) ve sistemi
yeniden başlatın; ayar programı için `AATextPrefs` dosyasını (ikonuyla)
`SYS:Prefs` içine, font kurucu için `AATextManager` dosyasını (ikonuyla)
`SYS:System` içine ve `Libs/freetype2.library` dosyasını `LIBS:` içine kopyalayın
(eski bir `LIBS:freetype2.library` 1.x varsa önce `freetype2.library.bak` olarak saklayın). Ayrıntılı kullanım kılavuzu:
[docs/AAText_TR.txt](docs/AAText_TR.txt).

**Lisans:** [MIT](LICENSE). Ticari ya da ticari olmayan her amaçla
kullanılabilir, değiştirilebilir ve dağıtılabilir; tek şart telif satırının
(geliştiriciye atfın) korunmasıdır. İstisna: `src/metrics.c` AROS'tan
türetilmiştir ve [AROS Public License 1.1](LICENSE.APL) kapsamındadır.
FreeType'a ait atıf yukarıdaki İngilizce bölümde.

**Hata bildirimi ve öneriler:** [Issues](https://github.com/Sdursun/AAText/issues)
