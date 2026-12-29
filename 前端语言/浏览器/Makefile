# Build the Panjara browser with rustc only (no Cargo, no external crates).
# The browser embeds its Panjara page and the three bundled Kartuli examples.
RUSTC ?= rustc
RUSTFLAGS ?= --edition 2021 -O -D warnings

SOURCES := src/main.rs src/browser.rs src/parser.rs src/eval.rs src/canvas.rs src/gfx.rs
ASSETS := 页面/browser.pjr ../../后端语言/示例/feature.ktl \
          ../../后端语言/示例/recursion.ktl ../../后端语言/示例/io.ktl

.PHONY: all clean
all: panjara

panjara: $(SOURCES) $(ASSETS)
	$(RUSTC) $(RUSTFLAGS) src/main.rs -o $@

clean:
	rm -f panjara
