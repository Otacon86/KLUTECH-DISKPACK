# Makefile für KLUTECH-DiskPack
# Kompatibel mit GNU Make / Mingw32-make
# Zielplattformen: MS-DOS 6.x und Windows ab 95

ASM = wcl
CC = gcc
PY = python

BIN_DIR = bin
OBJ_DOS = obj\dos
OBJ_WIN = obj\win
LIBS = comctl32,shell32,user32

.PHONY: all asm c py dos dos_large windows run clean help

all: help ## Vollständigen Bau anzeigen und helfen

asm: ## ASM-Quelldateien assemblieren (NASM/MASM/TASW)
	@echo "Assembler-Ziel ist konfiguriert als: $(ASM)"
	@echo "Verwende build.bat oder passe ASM-Variable im Makefile an."

c: ## C-Quellen kompilieren (GCC / Open Watcom / Clang)
	@echo "C-Kompiler ist: $(CC)"
ifeq ($(CC),gcc)
	@echo "GCC-Modus aktiviert"
endif
ifdef WATCOM
	@echo "Open Watcom-Modus aktiviert"
endif

py: ## Python-Hilfsskripte ausführen oder prüfen
	@$(PY) --version
	@echo "Prüfe scripts\release.py..."

dos: ## MS-DOS 6.00 Tool (KDPACK.EXE) über Open Watcom bauen (Compact Model -mc)
	@echo "Building MS-DOS target with Open Watcom (Compact Model -mc)..."
ifndef WATCOM
	@echo FEHLER: WATCOM-Umgebung nicht gesetzt. Siehe build.bat.
	@exit 1
else
	@if not exist "$(BIN_DIR)" mkdir "$(BIN_DIR)"
	@if not exist "$(OBJ_DOS)" mkdir "$(OBJ_DOS)"
	@wcl -bt=dos -mc -3 -k16384 -wx -DKDP_DECOMPRESS_ONLY -c -Isrc\common -Isrc\unpack_dos src\common\crc32.c -fo=$(OBJ_DOS)\crc32.obj && \
	wcl -bt=dos -mc -3 -k16384 -wx -DKDP_DECOMPRESS_ONLY -c -Isrc\common -Isrc\unpack_dos src\common\kdp_comp.c -fo=$(OBJ_DOS)\kdp_comp.obj && \
	wcl -bt=dos -mc -3 -k16384 -wx -DKDP_DECOMPRESS_ONLY -c -Isrc\common -Isrc\unpack_dos src\unpack_dos\kdp_unpack.c -fo=$(OBJ_DOS)\kdp_unpack.obj && \
	wcl -bt=dos -mc -3 -k16384 -wx "$(OBJ_DOS)\crc32.obj" "$(OBJ_DOS)\kdp_comp.obj" "$(OBJ_DOS)\kdp_unpack.obj" -fe=$(BIN_DIR)\KDPACK.EXE
	@echo OK: $(BIN_DIR)\KDPACK.EXE erstellt. (Compact Model -mc)
endif

dos_large: ## MS-DOS 6.00 Tool (KDPACK.EXE) über Open Watcom bauen (Compact Model -mc, Alias für dos)
	@echo "Building MS-DOS target with Open Watcom (Compact Model -mc)..."
	@echo "Hinweis: Large Model (-ml) wird nicht mehr unterstuetzt. Compact Model ist robuster."
ifndef WATCOM
	@echo FEHLER: WATCOM-Umgebung nicht gesetzt. Siehe build.bat.
	@exit 1
else
	@if not exist "$(BIN_DIR)" mkdir "$(BIN_DIR)"
	@if not exist "$(OBJ_DOS)" mkdir "$(OBJ_DOS)"
	@wcl -bt=dos -mc -3 -k16384 -wx -DKDP_DECOMPRESS_ONLY -c -Isrc\common -Isrc\unpack_dos src\common\crc32.c -fo=$(OBJ_DOS)\crc32.obj && \
	wcl -bt=dos -mc -3 -k16384 -wx -DKDP_DECOMPRESS_ONLY -c -Isrc\common -Isrc\unpack_dos src\common\kdp_comp.c -fo=$(OBJ_DOS)\kdp_comp.obj && \
	wcl -bt=dos -mc -3 -k16384 -wx -DKDP_DECOMPRESS_ONLY -c -Isrc\common -Isrc\unpack_dos src\unpack_dos\kdp_unpack.c -fo=$(OBJ_DOS)\kdp_unpack.obj && \
	wcl -bt=dos -mc -3 -k16384 -wx "$(OBJ_DOS)\crc32.obj" "$(OBJ_DOS)\kdp_comp.obj" "$(OBJ_DOS)\kdp_unpack.obj" -fe=$(BIN_DIR)\KDPACK.EXE
	@echo OK: $(BIN_DIR)\KDPACK.EXE erstellt. (Compact Model -mc)
endif

run: dos ## Im Emulator starten (sofern DOSBOX verfügbar)
	@if exist "$(BIN_DIR)\KDPACK.EXE" (
		@echo "Starte KDPACK.EXE im Emulator..."
		@if exist "C:\dosbox\dosbox.exe" (
			"C:\dosbox\dosbox.exe" -c "KDPACK.EXE A:\PAKET1.000 C:\PAKET1" -c "exit"
		) else (
			@echo DOSBOX nicht gefunden – Pfad: C:\dosbox\dosbox.exe
		)
	)

clean: ## Alle generierten Objekt-, Map-, List- und Binärdateien löschen
	@echo "Räume Build-Artefakte auf..."
	@if exist "obj" rmdir /s /q "obj"
	@if exist "bin" rmdir /s /q "bin"
	@if exist "*.err" del /q "*.err"
	@echo OK: Artefakte entfernt.

help: ## Diese Hilfe anzeigen (Standardziel bei `make`)
	@echo "================================================================="
	@echo "KLUTECH-DiskPack Makefile – verfügbare Targets"
	@echo "================================================================="
	@echo ""
	@grep -E '^[a-zA-Z_-]+:.*?## .*$$' Makefile | sort | awk 'BEGIN {FS = ":.*?## "} {printf "  %-15s %s\n", $$1, $$2}'
	@echo ""
	@echo "Weitere Infos: build.bat, .clinerules, .gitignore"
	@echo "================================================================="