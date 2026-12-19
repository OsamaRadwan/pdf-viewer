CXX = g++
CPPFLAGS = -Isrc -isystem .build/pdfium/include -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DNOMINMAX -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -D_WIN32_IE=0x0A00
CXXFLAGS = -std=c++20 -Os -Wall -Wextra -Wpedantic -Wno-missing-field-initializers -ffunction-sections -fdata-sections -MMD -MP
LDFLAGS = -static -municode -Wl,--gc-sections,--no-insert-timestamp -s
LIBS = .build/pdfium/bin/pdfium.dll -lcomctl32 -lcomdlg32 -lshell32 -lshlwapi -lole32 -loleaut32 -luuid -lgdi32 -luser32 -lwinspool -lmsimg32 -ldwmapi -lwinhttp -luxtheme -lpsapi -loleacc -ladvapi32
LIBS += -licu -lnormaliz
COMMON = .build/core.o .build/storage.o .build/engine.o .build/edit_engine.o .build/printing.o
SHELL_OBJS = .build/main.o .build/window.o .build/theme.o .build/commands.o .build/session.o .build/canvas.o .build/dialogs.o .build/worker.o .build/resources.o .build/editing.o .build/edit_canvas.o
.PHONY: app probe tests ui bench
app: dist/PDFViewer.exe
probe: .build/probe.exe
tests: .build/tests.exe
ui: app .build/ui.exe
bench: app .build/bench.exe
.build/%.o: src/%.cpp
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
.build/%.o: tests/%.cpp
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@
.build/resources.o: assets/viewer.rc assets/viewer.manifest assets/viewer.ico src/ids.h
	windres -Iassets -Isrc --codepage=65001 -O coff $< -o $@
dist/PDFViewer.exe: $(COMMON) $(SHELL_OBJS)
	$(CXX) $(LDFLAGS) -mwindows $^ $(LIBS) -o $@
.build/probe.exe: $(COMMON) .build/probe.o
	$(CXX) $(LDFLAGS) $^ $(LIBS) -o $@
.build/tests.exe: $(COMMON) .build/tests.o .build/editor_tests.o .build/worker.o
	$(CXX) $(LDFLAGS) $^ $(LIBS) -o $@
.build/ui.exe: .build/ui.o $(COMMON) $(SHELL_OBJS)
	$(CXX) $(LDFLAGS) $^ $(LIBS) -o $@
.build/bench.exe: .build/bench.o .build/accessibility.o .build/explorer.o
	$(CXX) $(LDFLAGS) $^ -luser32 -lpsapi -lole32 -loleaut32 -luuid -lshell32 -ladvapi32 -o $@
-include $(wildcard .build/*.d)
