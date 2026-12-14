# Makefile für KLUTECH-DiskPack
# Kompatibel mit GNU Make / Mingw32-make
# Zielplattformen: MS-DOS 6.x und Windows ab 95

# =============================================================================
# Variablen – konfigurierbare Compiler/Tools
# =============================================================================

# Assembler (NASM, MASM, TASW – hier default auf Open Watcom-internen Assembler setzen)
ASM = wcl

# C-Kompiler: GCC, Open Watcom, Clang
# Standard: GCC, kann aber auf open-watcom oder clang umgeschaltet werden
CC = gcc

# Python-Interpreter für Skripte
PYTHON = python

# =============================================================================
# Phony Targets
# =============================================================================

.PHONY: all asm c py dos run clean help

# Default-Ziel: zeige Help und baue alles
all: help ## Vollständigen Bau anzeigen und helfen

# -------------------------------------------------------
# Assembler: Assemblieren von ASM-Quelldateien
# -------------------------------------------------------
asm: ## ASM-Quelldateien assemblieren (NASM/MASM/TASW)
	@echo "Assembler-Ziel ist konfiguriert als: $(ASM)"
	@echo "Verwende build.bat oder passe ASM-Variable im Makefile an."

# -------------------------------------------------------
# C: Kompilieren der C-Quellen
# -------------------------------------------------------
c: ## C-Quellen kompilieren (GCC / Open Watcom / Clang)
	@echo "C-Kompiler ist: $(CC)"
	@ifeq ($(CC),gcc)
	@echo "GCC-Modus aktiviert"
	@endif
	@ifdef WATCOM
	@echo "Open Watcom-Modus aktiviert"
	@endif

# -------------------------------------------------------
# Python: Python-Hilfsskripte ausführen/prüfen
# -------------------------------------------------------
py: ## Python-Hilfsskripte ausführen oder prüfen
	@$(PYTHON) --version
	@echo "Keine Python-Skripte im Root definiert – prüfe src/..."

# -------------------------------------------------------
# DOS: MS-DOS 6.00 Tool über Open Watcom bauen
# -------------------------------------------------------
dos: ## MS-DOS 6.00 Tool (KDPACK.EXE) über Open Watcom bauen
	@echo "Building MS-DOS target with Open Watcom..."
	@ifndef WATCOM
	@echo FEHLER: WATCOM-Umgebung nicht gesetzt. Siehe build.bat.
	@else
	@wcl -bt=dos -ms -3 -k8192 -wx -DKDP_DECOMPRESS_ONLY -c -Isrc\common -Isrc\unpack_dos src\common\crc32.c -fo=obj\dos\crc32.obj
	@wcl -bt=dos -ms -3 -k8192 -wx -DKDP_DECOMPRESS_ONLY -c -Isrc\common -Isrc\unpack_dos src\common\kdp_comp.c -fo=obj\dos\kdp_comp.obj
	@wcl -bt=dos -ms -3 -k8192 -wx -DKDP_DECOMPRESS_ONLY -c -Isrc\common -Isrc\unpack_dos src\unpack_dos\kdp_unpack.c -fo=obj\dos\kdp_unpack.obj
	@wcl -bt=dos -ms -3 -k8192 -wx "$(OBJ_DOS)\crc32.obj" "$(OBJ_DOS)\kdp_comp.obj" "$(OBJ_DOS)\kdp_unpack.obj" -fe=bin\KDPACK.EXE
	@echo OK: bin\KDPACK.EXE erstellt.
	@endif

# -------------------------------------------------------
# Run: Im Emulator starten (DOSBox / DOSBox-X)
# -------------------------------------------------------
run: dos ## Im Emulator starten (sofern DOSBOX verfügbar)
	@if exist "bin\KDPACK.EXE" begin
	@echo "Starte KDPACK.EXE im Emulator..."
	@if exist "C:\dosbox\dosbox.exe" (
			"C:\dosbox\dosbox.exe" -c "KDPACK.EXE A:\PAKET1.000 C:\PAKET1" -c "exit"
		) else (
			@echo DOSBOX nicht gefunden – Pfad: C:\dosbox\dosbox.exe
		)
	@end

# -------------------------------------------------------
# Clean: Löschen aller generierten Dateien
# -------------------------------------------------------
clean: ## Alle generierten Objekt-, Map-, List- und Binärdateien löschen
	@echo "Räumme Build-Artefakte auf..."
	@if exist "obj" rmdir /s /q "obj"
	@if exist "bin" rmdir /s /q "bin"
	@if exist "*.err" del /q "*.err"
	@echo OK: Artefakte entfernt.

# -------------------------------------------------------
# Help: Standardziel – deutsche Beschreibungen aller Targets
# -------------------------------------------------------
help: ## Diese Hilfe anzeigen (Standardziel bei `make`)
	@echo "================================================================="
	@echo "KLUTECH-DiskPack Makefile – verfügbare Targets"
	@echo "================================================================="
	@echo ""
	@grep -E '^[a-zA-Z_-]+:.*?## .*$$' Makefile | sort | awk 'BEGIN {FS = ":.*?## "} {printf "  %-15s %s\n", $$1, $$2}'
	@echo ""
	@echo "Weitere Infos: build.bat, .clinerules, .gitignore"
	@echo "================================================================="