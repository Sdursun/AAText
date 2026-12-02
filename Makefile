# AAText - antialiased Text() patch for AmigaOS 3.2
#
#   make            release build (68020+)
#   make DEBUG=1    debug build with serial kprintf output
#   make CPU=68060  build for 68060
#   make USE_AATEXTLIB=1   FreeType from freetype2.library 2.x instead of built in
#                   (build/<cpu>-lib/AAText; headers in include/freetype2lib)
#
# Normally invoked inside Docker via build.ps1.
# FreeType sources are fetched with tools/fetch-freetype.sh.

PREFIX  ?= /opt/amiga/bin/m68k-amigaos-
CC      := $(PREFIX)gcc
AS      := $(PREFIX)gcc
AR      := $(PREFIX)ar
STRIP   := $(PREFIX)strip

CPU     ?= 68020
DEBUG   ?= 0
USE_AATEXTLIB ?= 0

FT_VER  := 2.15.0
FT_DIR  := third_party/freetype-$(FT_VER)

BUILDDIR := build/$(CPU)$(if $(filter 1,$(DEBUG)),-debug,)$(if $(filter 1,$(USE_AATEXTLIB)),-lib,)
TARGET   := $(BUILDDIR)/AAText

ARCHFLAGS := -m$(CPU) -noixemul
CFLAGS  := $(ARCHFLAGS) -O2 -fomit-frame-pointer \
           -Wall -Wextra -Wno-unused-parameter -Isrc \
           -I$(FT_DIR)/include -Isrc/ft \
           -DFT_CONFIG_OPTIONS_H="<aa_ftoption.h>" \
           -DFT_CONFIG_MODULES_H="<aa_ftmodule.h>"
FT_CFLAGS := $(ARCHFLAGS) -O2 -fomit-frame-pointer -DFT2_BUILD_LIBRARY -Wno-attributes \
           -I$(FT_DIR)/include -Isrc/ft \
           -DFT_CONFIG_OPTIONS_H="<aa_ftoption.h>" \
           -DFT_CONFIG_MODULES_H="<aa_ftmodule.h>"
ASFLAGS := $(ARCHFLAGS)
LDFLAGS := $(ARCHFLAGS)
LIBS    := -lm

ifeq ($(DEBUG),1)
CFLAGS  += -DDEBUG
endif

# FreeType in the program, or from freetype2.library 2.x: then only AAText's
# memory functions (aa_ftsystem.c) are linked, the rest is in the library
ifeq ($(USE_AATEXTLIB),1)
CFLAGS  += -DAA_USE_AATEXTLIB -Iinclude/freetype2lib
FT_LINK  = $(BUILDDIR)/ft/aa_ftsystem.o
else
FT_LINK  = $(FT_LIB)
endif

SRCS_C := src/main.c src/patch.c src/render.c src/metrics.c src/prefs.c \
          src/glyphs.c src/otag.c src/aaclient.c src/debug.c src/charsets.c src/charsetfile.c src/fontfile.c \
          src/startup.c src/directread.c
SRCS_S := src/stub.s src/permstub.s src/cgx.s
OBJS   := $(patsubst src/%.c,$(BUILDDIR)/%.o,$(SRCS_C)) \
          $(patsubst src/%.s,$(BUILDDIR)/%.o,$(SRCS_S))

# FreeType: single-file module builds
FT_SRCS := $(FT_DIR)/src/base/ftinit.c \
           $(FT_DIR)/src/base/ftbase.c \
           $(FT_DIR)/src/base/ftdebug.c \
           $(FT_DIR)/src/base/ftsynth.c \
           $(FT_DIR)/src/base/ftbitmap.c \
           $(FT_DIR)/src/sfnt/sfnt.c \
           $(FT_DIR)/src/truetype/truetype.c \
           $(FT_DIR)/src/smooth/smooth.c \
           $(FT_DIR)/src/autofit/autofit.c \
           $(FT_DIR)/src/cff/cff.c \
           $(FT_DIR)/src/psaux/psaux.c \
           $(FT_DIR)/src/pshinter/pshinter.c \
           $(FT_DIR)/src/psnames/psnames.c \
           src/ft/aa_ftsystem.c
FT_OBJS := $(addprefix $(BUILDDIR)/ft/,$(notdir $(FT_SRCS:.c=.o)))
FT_LIB  := $(BUILDDIR)/libft.a

vpath %.c $(sort $(dir $(FT_SRCS)))

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(OBJS) $(FT_LINK)
	$(CC) $(LDFLAGS) -o $@ $(OBJS) $(FT_LINK) $(LIBS)
ifneq ($(DEBUG),1)
	$(STRIP) --strip-unneeded $@
endif
	@ls -l $@

$(BUILDDIR)/%.o: src/%.c src/*.h | $(BUILDDIR)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILDDIR)/%.o: src/%.s | $(BUILDDIR)
	$(AS) $(ASFLAGS) -c -o $@ $<

$(FT_LIB): $(FT_OBJS)
	rm -f $@
	$(AR) rcs $@ $^

$(BUILDDIR)/ft/%.o: %.c src/ft/aa_ftoption.h src/ft/aa_ftmodule.h | $(BUILDDIR)/ft
	$(CC) $(FT_CFLAGS) -c -o $@ $<

$(BUILDDIR) $(BUILDDIR)/ft:
	mkdir -p $@

$(FT_DIR)/include/ft2build.h:
	@echo "FreeType sources missing: run tools/fetch-freetype.sh"; exit 1

$(OBJS) $(FT_OBJS): | $(FT_DIR)/include/ft2build.h

clean:
	rm -rf build

# Host-side smoke test (run under vamos, see test.ps1)
TEST_OBJS := $(BUILDDIR)/prefs.o $(BUILDDIR)/glyphs.o $(BUILDDIR)/metrics.o \
             $(BUILDDIR)/otag.o $(BUILDDIR)/debug.o $(BUILDDIR)/charsets.o $(BUILDDIR)/charsetfile.o $(BUILDDIR)/fontfile.o $(BUILDDIR)/fontscan.o \
             $(BUILDDIR)/otagfile.o $(BUILDDIR)/fontinfo.o $(BUILDDIR)/fontinstall.o \
             $(BUILDDIR)/startup.o $(BUILDDIR)/stub.o $(BUILDDIR)/prefswrite.o

.PHONY: test
test: $(BUILDDIR)/fttest

$(BUILDDIR)/fttest: tests/fttest.c $(TEST_OBJS) $(FT_LIB)
	$(CC) $(CFLAGS) -o $@ tests/fttest.c $(TEST_OBJS) $(FT_LIB) $(LIBS)

# lcdtest: subpixel (LCD) antialiasing test, see tests/lcdtest.c
.PHONY: lcdtest
lcdtest: $(BUILDDIR)/lcdtest

$(BUILDDIR)/lcdtest: tests/lcdtest.c $(FT_LIB) $(BUILDDIR)/cgx.o
	$(CC) $(CFLAGS) -o $@ tests/lcdtest.c $(BUILDDIR)/cgx.o $(FT_LIB) $(LIBS)

# MUI GUIs: MUI 3.8 headers from Aminet (tools/fetch-mui.sh), inline
# functions made with sfdc; MUI_NewObject() from src/mui/muistubs.c
MUI_INC   := third_party/mui/include
MUI_FLAGS := -I$(MUI_INC) -DNO_INLINE_STDARG

$(MUI_INC)/libraries/mui.h:
	@echo "MUI headers missing: run tools/fetch-mui.sh"; exit 1

# muitest: the MUI 3.8 classes the MUI GUIs use, see tests/muitest.c
.PHONY: muitest
muitest: $(BUILDDIR)/muitest

$(BUILDDIR)/muitest: tests/muitest.c src/mui/muistubs.c $(MUI_INC)/libraries/mui.h
	$(CC) $(CFLAGS) $(MUI_FLAGS) -Wno-pointer-sign -o $@ tests/muitest.c \
		src/mui/muistubs.c -lamiga

# lcdtest-ct: the same with FreeType's ClearType style LCD rendering and
# its filters (FT_CONFIG_OPTION_SUBPIXEL_RENDERING), in a FreeType of its
# own: AAText's FreeType stays as it is
CT_DIR  := $(BUILDDIR)/ftct
CT_OBJS := $(addprefix $(CT_DIR)/,$(notdir $(FT_SRCS:.c=.o)))
CT_LIB  := $(CT_DIR)/libft.a

.PHONY: lcdtest-ct
lcdtest-ct: $(BUILDDIR)/lcdtest-ct

$(CT_DIR)/%.o: %.c src/ft/aa_ftoption.h src/ft/aa_ftmodule.h
	@mkdir -p $(CT_DIR)
	$(CC) $(FT_CFLAGS) -DFT_CONFIG_OPTION_SUBPIXEL_RENDERING -c -o $@ $<

$(CT_LIB): $(CT_OBJS)
	rm -f $@
	$(AR) rcs $@ $^

$(BUILDDIR)/lcdtest-ct: tests/lcdtest.c $(CT_LIB) $(BUILDDIR)/cgx.o
	$(CC) $(CFLAGS) -DFT_CONFIG_OPTION_SUBPIXEL_RENDERING -DLCD_CLEARTYPE \
		-o $@ tests/lcdtest.c $(BUILDDIR)/cgx.o $(CT_LIB) $(LIBS)

# Release archive for Aminet: build/dist/AAText.lha + AAText.readme
# (docs are UTF-8 in the repository; the Turkish one is converted to
# ISO-8859-9, the usual Turkish character set on the Amiga)
DISTDIR := build/dist
# freetype2.library 2.x comes from its package, built in aatextlib/
AATEXTLIB_PKG ?= aatextlib/dist/freetype2
# harfbuzz.library goes along for programs that use it (AAText does not),
# from hblib's package (made first if it is not there)
HBLIB_PKG ?= hblib/dist/harfbuzz

.PHONY: dist
# AATEXTLIB_DIST=0: take freetype2.library from aatextlib/dist as it is
# (unchanged library: no new build number)
dist:
	$(MAKE) CPU=68020 DEBUG=0
	$(MAKE) CPU=68060 DEBUG=0
	$(MAKE) CPU=68020 DEBUG=1
	$(MAKE) CPU=68020 DEBUG=0 gui manager gui_mui manager_mui catalogs icons \
		compareversion
	$(if $(filter 0,$(AATEXTLIB_DIST)),@echo "freetype2.library: aatextlib/dist as it is",$(MAKE) -C aatextlib dist)
	rm -rf $(DISTDIR)
	mkdir -p $(DISTDIR)/AAText
	cp build/68020/AAText $(DISTDIR)/AAText/AAText
	cp build/68020/AATextPrefs $(ICON) $(DISTDIR)/AAText/
	# catalogs in an ASCII-named drawer: an archive name with ü and ç
	# came out as "t³rk_e" with another LhA (OS 3.1); the installer
	# copies them to LOCALE:Catalogs/türkçe
	d="$(DISTDIR)/AAText/Catalogs/turkish"; \
		mkdir -p "$$d" && cp $(CATALOG) "$$d/" && chmod 644 "$$d/aatextprefs.catalog"
	chmod 644 $(DISTDIR)/AAText/AATextPrefs.info
	cp build/68060/AAText $(DISTDIR)/AAText/AAText.060
	cp build/68020-debug/AAText $(DISTDIR)/AAText/AAText.debug
	cp docs/AAText_EN.txt docs/AAText.prefs.example $(DISTDIR)/AAText/
	cp LICENSE $(DISTDIR)/AAText/LICENSE.txt
	cp LICENSE.APL $(DISTDIR)/AAText/LICENSE.APL.txt
	# font installer and its library (from the freetype2.library package:
	# Libs/freetype2.library, LICENSE.txt, FTL.txt)
	cp build/68020/AATextManager $(MGR_ICON) $(DISTDIR)/AAText/
	chmod 644 $(DISTDIR)/AAText/AATextManager.info
	cp $(MGR_CATALOG) "$(DISTDIR)/AAText/Catalogs/turkish/"
	chmod 644 "$(DISTDIR)/AAText/Catalogs/turkish/aatextmanager.catalog"
	# for translators: catalog descriptions and empty translations
	mkdir -p $(DISTDIR)/AAText/Catalogs/Translations
	perl tools/mkcd.pl src/prefsgui/strings.h aatextprefs 1.0 $(DISTDIR)/AAText/Catalogs/Translations
	perl tools/mkcd.pl src/manager/strings.h aatextmanager 1.0 $(DISTDIR)/AAText/Catalogs/Translations
	cp catalogs/Translations-README.txt $(DISTDIR)/AAText/Catalogs/Translations/README.txt
	chmod 644 $(DISTDIR)/AAText/Catalogs/Translations/*
	# the MUI programs: the installer copies them under the same names
	mkdir -p $(DISTDIR)/AAText/MUI
	cp build/68020/AATextPrefs_MUI $(DISTDIR)/AAText/MUI/AATextPrefs
	cp build/68020/AATextManager_MUI $(DISTDIR)/AAText/MUI/AATextManager
	chmod 755 $(DISTDIR)/AAText/MUI/AATextPrefs $(DISTDIR)/AAText/MUI/AATextManager
	mkdir -p $(DISTDIR)/AAText/Libs
	cp $(AATEXTLIB_PKG)/Libs/freetype2.library $(DISTDIR)/AAText/Libs/
	cp $(AATEXTLIB_PKG)/LICENSE.txt $(DISTDIR)/AAText/LICENSE.aatext.txt
	cp $(AATEXTLIB_PKG)/FTL.txt $(DISTDIR)/AAText/FTL.txt
	cp $(AATEXTLIB_PKG)/LICENSE.libpng.txt $(AATEXTLIB_PKG)/LICENSE.zlib.txt \
		$(DISTDIR)/AAText/
	chmod 644 $(DISTDIR)/AAText/LICENSE.aatext.txt $(DISTDIR)/AAText/FTL.txt \
		$(DISTDIR)/AAText/LICENSE.libpng.txt $(DISTDIR)/AAText/LICENSE.zlib.txt
	chmod 755 $(DISTDIR)/AAText/Libs/freetype2.library $(DISTDIR)/AAText/AATextManager
	test -f $(HBLIB_PKG)/Libs/harfbuzz.library || $(MAKE) -C hblib dist
	cp $(HBLIB_PKG)/Libs/harfbuzz.library $(DISTDIR)/AAText/Libs/
	cp $(HBLIB_PKG)/LICENSE.txt $(DISTDIR)/AAText/LICENSE.harfbuzzlib.txt
	cp $(HBLIB_PKG)/LICENSE.harfbuzz.txt $(HBLIB_PKG)/LICENSE.ms-use.txt $(DISTDIR)/AAText/
	chmod 644 $(DISTDIR)/AAText/LICENSE.harfbuzzlib.txt $(DISTDIR)/AAText/LICENSE.harfbuzz.txt \
		$(DISTDIR)/AAText/LICENSE.ms-use.txt
	chmod 755 $(DISTDIR)/AAText/Libs/harfbuzz.library
	iconv -f UTF-8 -t ISO-8859-9 docs/AAText_TR.txt > $(DISTDIR)/AAText/AAText_TR.txt
	# installer script (Turkish strings and paths in ISO-8859-9) and its icon
	iconv -f UTF-8 -t ISO-8859-9 installer/Install-AAText > $(DISTDIR)/AAText/Install-AAText
	cp $(INST_ICON) $(DISTDIR)/AAText/Install-AAText.info
	chmod 644 $(DISTDIR)/AAText/Install-AAText $(DISTDIR)/AAText/Install-AAText.info
	# the installer's helper: compares freetype2.library builds
	cp build/68020/CompareVersion $(DISTDIR)/AAText/CompareVersion
	chmod 755 $(DISTDIR)/AAText/CompareVersion
	cp docs/AAText.readme $(DISTDIR)/AAText.readme
	chmod 644 $(DISTDIR)/AAText/*.txt $(DISTDIR)/AAText/*.example $(DISTDIR)/AAText.readme
	chmod 755 $(DISTDIR)/AAText/AAText $(DISTDIR)/AAText/AAText.060 $(DISTDIR)/AAText/AAText.debug \
		$(DISTDIR)/AAText/AATextPrefs
	cd $(DISTDIR) && lha ao5 --system-kanji-code=utf8 --archive-kanji-code=latin1 \
		AAText.lha AAText
	@ls -l $(DISTDIR)

# Preferences program (ReAction); objects in their own directory because
# both programs have a main.c
GUI_TARGET := $(BUILDDIR)/AATextPrefs
GUI_SRCS   := src/prefsgui/main.c src/prefsgui/core.c src/prefsgui/strings.c \
              src/prefs.c \
              src/prefswrite.c src/aaclient.c src/charsets.c src/charsetfile.c \
              src/manager/preview.c src/guihelp.c
GUI_OBJS   := $(patsubst src/%.c,$(BUILDDIR)/gui/%.o,$(GUI_SRCS)) \
              $(BUILDDIR)/gui/cgx.o

.PHONY: gui
gui: $(GUI_TARGET)

$(GUI_TARGET): $(GUI_OBJS)
	$(CC) $(LDFLAGS) -o $@ $^ -lamiga
ifneq ($(DEBUG),1)
	$(STRIP) --strip-unneeded $@
endif
	@ls -l $@

$(BUILDDIR)/gui/%.o: src/%.c src/*.h src/prefsgui/*.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Wno-pointer-sign -c -o $@ $<

# the mapping preview: AATextManager's, FreeType from freetype2.library 2.x
$(BUILDDIR)/gui/manager/preview.o: src/manager/preview.c src/manager/preview.h src/charsets.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -DAA_USE_AATEXTLIB -Iinclude/freetype2lib -Wno-pointer-sign -c -o $@ $<

$(BUILDDIR)/gui/cgx.o: src/cgx.s
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) -c -o $@ $<

# AATextPrefs for MUI 3.8: the same core, strings and preview
GUIMUI_TARGET := $(BUILDDIR)/AATextPrefs_MUI
GUIMUI_SRCS   := src/prefsgui_mui/main.c src/prefsgui/core.c \
                 src/prefsgui/strings.c src/prefs.c src/prefswrite.c \
                 src/aaclient.c src/charsets.c src/charsetfile.c src/mui/muistubs.c src/guihelp.c
GUIMUI_OBJS   := $(patsubst src/%.c,$(BUILDDIR)/guimui/%.o,$(GUIMUI_SRCS)) \
                 $(BUILDDIR)/gui/manager/preview.o $(BUILDDIR)/gui/cgx.o

.PHONY: gui_mui
gui_mui: $(GUIMUI_TARGET)

$(GUIMUI_TARGET): $(GUIMUI_OBJS)
	$(CC) $(LDFLAGS) -o $@ $^ -lamiga
ifneq ($(DEBUG),1)
	$(STRIP) --strip-unneeded $@
endif
	@ls -l $@

$(BUILDDIR)/guimui/%.o: src/%.c src/*.h src/prefsgui/*.h $(MUI_INC)/libraries/mui.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(MUI_FLAGS) -Wno-pointer-sign -c -o $@ $<

# Turkish catalog for AATextPrefs
CATALOG := build/catalogs/aatextprefs.catalog

.PHONY: catalogs
catalogs: $(CATALOG)

$(CATALOG): catalogs/turkish.ct src/prefsgui/strings.h tools/mkcatalog.pl
	@mkdir -p $(dir $@)
	perl tools/mkcatalog.pl src/prefsgui/strings.h catalogs/turkish.ct $@

# GlowIcon for AATextPrefs, from the PNG art in icons/
ICON := build/icons/AATextPrefs.info

.PHONY: icons
icons: $(ICON)

$(ICON): icons/AATextPrefs.png icons/AATextPrefs_sel.png tools/mkicon.py
	@mkdir -p $(dir $@)
	python3 -I tools/mkicon.py tool icons/AATextPrefs.png \
		icons/AATextPrefs_sel.png --stack 16384 -o $@

# Font installer; FreeType from freetype2.library 2.x
MGR_TARGET := $(BUILDDIR)/AATextManager
MGR_SRCS   := src/manager/main.c src/manager/gui.c src/manager/core.c src/manager/settings.c src/manager/preview.c src/manager/update.c src/manager/strings.c src/prefs.c src/debug.c src/fontinstall.c src/fontinfo.c \
              src/otagfile.c src/otag.c src/charsets.c src/charsetfile.c src/fontscan.c src/fontfile.c \
              src/aaclient.c src/guihelp.c
MGR_OBJS   := $(patsubst src/%.c,$(BUILDDIR)/mgr/%.o,$(MGR_SRCS)) $(BUILDDIR)/mgr/cgx.o
# the Download tab's web fonts come in .zip and .tar.gz archives: zlib's
# inflate (third_party/zlib-1.4, from tools/fetch-libpng.sh)
MGR_ZLIB_DIR := third_party/zlib-1.4
MGR_ZLIB   := inflate inftrees inffast zutil adler32 crc32
MGR_OBJS   += $(BUILDDIR)/mgr/manager/archive.o $(BUILDDIR)/mgr/manager/lzx.o               $(addprefix $(BUILDDIR)/mgr/zlib/,$(addsuffix .o,$(MGR_ZLIB)))

.PHONY: manager
manager: $(MGR_TARGET)

$(MGR_TARGET): $(MGR_OBJS)
	$(CC) $(LDFLAGS) -o $@ $^ -lamiga
ifneq ($(DEBUG),1)
	$(STRIP) --strip-unneeded $@
endif
	@ls -l $@

$(BUILDDIR)/mgr/%.o: src/%.c src/*.h src/manager/*.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -DAA_USE_AATEXTLIB -Iinclude/freetype2lib -I$(MGR_ZLIB_DIR) -Wno-pointer-sign -c -o $@ $<

$(BUILDDIR)/mgr/zlib/%.o: $(MGR_ZLIB_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(ARCHFLAGS) -O2 -fomit-frame-pointer -I$(MGR_ZLIB_DIR) -c -o $@ $<

# archive test (tests/arctest.c): AATextManager's archive code alone
.PHONY: arctest
arctest: $(BUILDDIR)/arctest
$(BUILDDIR)/arctest: tests/arctest.c $(BUILDDIR)/mgr/manager/archive.o $(BUILDDIR)/mgr/manager/lzx.o $(addprefix $(BUILDDIR)/mgr/zlib/,$(addsuffix .o,$(MGR_ZLIB)))
	$(CC) $(CFLAGS) -I$(MGR_ZLIB_DIR) -o $@ $^

# AATextManager for MUI 3.8: the same program with gui.c from manager_mui
MGRMUI_TARGET := $(BUILDDIR)/AATextManager_MUI
MGRMUI_OBJS   := $(filter-out $(BUILDDIR)/mgr/manager/gui.o,$(MGR_OBJS)) \
                 $(BUILDDIR)/mgrmui/manager_mui/gui.o \
                 $(BUILDDIR)/mgrmui/mui/muistubs.o

.PHONY: manager_mui
manager_mui: $(MGRMUI_TARGET)

$(MGRMUI_TARGET): $(MGRMUI_OBJS)
	$(CC) $(LDFLAGS) -o $@ $^ -lamiga
ifneq ($(DEBUG),1)
	$(STRIP) --strip-unneeded $@
endif
	@ls -l $@

$(BUILDDIR)/mgrmui/%.o: src/%.c src/*.h src/manager/*.h $(MUI_INC)/libraries/mui.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(MUI_FLAGS) -Wno-pointer-sign -c -o $@ $<

# Turkish catalog for AATextManager
MGR_CATALOG := build/catalogs/aatextmanager.catalog
catalogs: $(MGR_CATALOG)

$(MGR_CATALOG): catalogs/manager-turkish.ct src/manager/strings.h tools/mkcatalog.pl
	@mkdir -p $(dir $@)
	perl tools/mkcatalog.pl src/manager/strings.h catalogs/manager-turkish.ct $@

# GlowIcon for AATextManager; the PNG art is drawn by
# tools/mkmanagericon.py from the AATextPrefs icon
MGR_ICON := build/icons/AATextManager.info
INST_ICON := build/icons/Install-AAText.info
icons: $(MGR_ICON) $(INST_ICON)

# project icon of the installer script, opened with the OS 3.2 Installer
$(INST_ICON): icons/AATextManager.png icons/AATextManager_sel.png tools/mkicon.py
	@mkdir -p $(dir $@)
	python3 -I tools/mkicon.py project icons/AATextManager.png 		icons/AATextManager_sel.png --deftool SYS:System/Installer 		--tooltype APPNAME=AAText --tooltype MINUSER=NOVICE 		--tooltype DEFUSER=AVERAGE -o $@

$(MGR_ICON): icons/AATextManager.png icons/AATextManager_sel.png tools/mkicon.py
	@mkdir -p $(dir $@)
	python3 -I tools/mkicon.py tool icons/AATextManager.png \
		icons/AATextManager_sel.png --stack 65536 -o $@

$(BUILDDIR)/mgr/cgx.o: src/cgx.s
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) -c -o $@ $<

# The update check uses AmiSSL 5 (headers from its SDK, fetched with
# tools/fetch-amissl.sh); amissl.library itself is opened at run time.
AMISSL_INC := third_party/amissl-sdk/AmiSSL/Developer/include

$(BUILDDIR)/mgr/manager/update.o: src/manager/update.c src/manager/update.h
	@test -f $(AMISSL_INC)/proto/amissl.h || \
		{ echo "AmiSSL SDK missing: run tools/fetch-amissl.sh"; exit 1; }
	@mkdir -p $(dir $@)
	$(CC) $(ARCHFLAGS) -O2 -fomit-frame-pointer -Wall -Isrc -I$(AMISSL_INC) \
		-c -o $@ $<

# CompareVersion: Install-AAText's helper, compares the $VER numbers of
# the installed and the new freetype2.library (2.15 < 2.15.0.5)
.PHONY: compareversion
compareversion: $(BUILDDIR)/CompareVersion

$(BUILDDIR)/CompareVersion: installer/CompareVersion.c
	@mkdir -p $(dir $@)
	$(CC) -m68020 -O2 -noixemul -Wall -s -o $@ $<
