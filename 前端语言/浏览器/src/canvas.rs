//! Panjara's pixel canvas: a thin, typed wrapper over the self-drawn
//! `FrameBuffer` in `gfx.rs`.
//!
//! Every drawing builtin in `eval.rs` ends up here as an i64-coordinate call
//! into CoreGraphics-backed flat colour fills, rounded shapes, arcs, shadows
//! and CoreText glyph runs.  Colours travel through Panjara as 0xAARRGGBB
//! integers; fonts are selected by a small set of names.  Nothing in this
//! module creates HTML, CSS, JS, a WebView or a control from a UI toolkit.

use crate::gfx::{self, Color, Font, FrameBuffer};

pub const COLOR_ALPHA_MASK: u64 = 0xFF00_0000;

pub fn rgb(r: i64, g: i64, b: i64) -> Result<u32, String> {
    for (value, name) in [(r, "r"), (g, "g"), (b, "b")] {
        if !(0..=255).contains(&value) {
            return Err(format!("rgb {} must be in 0..255, got {}", name, value));
        }
    }
    Ok(0xFF00_0000 | ((r as u32) << 16) | ((g as u32) << 8) | (b as u32))
}

pub fn with_alpha(color: u32, a: i64) -> Result<u32, String> {
    if !(0..=255).contains(&a) {
        return Err(format!("alpha must be in 0..255, got {}", a));
    }
    Ok((color & 0x00FF_FFFF) | ((a as u32) << 24))
}

pub fn unpack(color: u32) -> Color {
    Color::rgba(
        ((color >> 16) & 0xFF) as u8,
        ((color >> 8) & 0xFF) as u8,
        (color & 0xFF) as u8,
        ((color >> 24) & 0xFF) as u8,
    )
}

pub fn font_by_name(name: &str) -> Result<Font, String> {
    match name.to_ascii_lowercase().as_str() {
        "sans" => Ok(Font::Sans),
        "sans_bold" | "bold" => Ok(Font::SansBold),
        "display" => Ok(Font::Display),
        "display_bold" => Ok(Font::DisplayBold),
        "mono" => Ok(Font::Mono),
        "mono_bold" => Ok(Font::MonoBold),
        other => Err(format!(
            "unknown font '{}' (use sans, sans_bold, display, display_bold, mono, mono_bold)",
            other
        )),
    }
}

pub struct Canvas {
    pub fb: FrameBuffer,
}

impl Canvas {
    pub fn new(width: usize, height: usize) -> Canvas {
        Canvas {
            fb: FrameBuffer::new(width, height),
        }
    }

    pub fn width(&self) -> usize {
        self.fb.width()
    }

    pub fn height(&self) -> usize {
        self.fb.height()
    }

    pub fn clear(&mut self, color: u32) {
        self.fb.clear(unpack(color));
    }

    pub fn fill(&mut self, x: i64, y: i64, w: i64, h: i64, color: u32) {
        self.fb
            .fill_rect(x as f32, y as f32, w as f32, h as f32, unpack(color));
    }

    pub fn stroke(&mut self, x: i64, y: i64, w: i64, h: i64, color: u32, line_width: i64) {
        self.fb.stroke_rect(
            x as f32,
            y as f32,
            w as f32,
            h as f32,
            unpack(color),
            line_width.max(1) as f32,
        );
    }

    pub fn fill_rounded(
        &mut self,
        x: i64,
        y: i64,
        w: i64,
        h: i64,
        radius: i64,
        color: u32,
    ) {
        self.fb.fill_rounded(
            x as f32,
            y as f32,
            w as f32,
            h as f32,
            radius.max(0) as f32,
            unpack(color),
        );
    }

    pub fn stroke_rounded(
        &mut self,
        x: i64,
        y: i64,
        w: i64,
        h: i64,
        radius: i64,
        color: u32,
        line_width: i64,
    ) {
        self.fb.stroke_rounded(
            x as f32,
            y as f32,
            w as f32,
            h as f32,
            radius.max(0) as f32,
            unpack(color),
            line_width.max(1) as f32,
        );
    }

    pub fn shadow(
        &mut self,
        x: i64,
        y: i64,
        w: i64,
        h: i64,
        radius: i64,
        spread: i64,
        alpha: i64,
    ) {
        self.fb.shadow(
            x as f32,
            y as f32,
            w as f32,
            h as f32,
            radius.max(0) as f32,
            spread.max(0) as f32,
            alpha.clamp(0, 255) as u8,
        );
    }

    pub fn line(
        &mut self,
        x1: i64,
        y1: i64,
        x2: i64,
        y2: i64,
        color: u32,
        line_width: i64,
    ) {
        self.fb.line(
            x1 as f32,
            y1 as f32,
            x2 as f32,
            y2 as f32,
            line_width.max(1) as f32,
            unpack(color),
        );
    }

    pub fn circle(&mut self, cx: i64, cy: i64, radius: i64, color: u32) {
        self.fb
            .fill_circle(cx as f32, cy as f32, radius as f32, unpack(color));
    }

    pub fn circle_stroke(
        &mut self,
        cx: i64,
        cy: i64,
        radius: i64,
        color: u32,
        line_width: i64,
    ) {
        self.fb.stroke_circle(
            cx as f32,
            cy as f32,
            radius as f32,
            unpack(color),
            line_width.max(1) as f32,
        );
    }

    pub fn arc(
        &mut self,
        cx: i64,
        cy: i64,
        inner: i64,
        outer: i64,
        start: i64,
        sweep: i64,
        color: u32,
    ) {
        self.fb.fill_arc_ring(
            cx as f32,
            cy as f32,
            inner as f32,
            outer as f32,
            start as f32,
            sweep as f32,
            unpack(color),
        );
    }

    pub fn gradient(
        &mut self,
        x: i64,
        y: i64,
        w: i64,
        h: i64,
        top: u32,
        bottom: u32,
        vertical: bool,
    ) {
        self.fb.gradient_rect(
            x as f32,
            y as f32,
            w as f32,
            h as f32,
            unpack(top),
            unpack(bottom),
            vertical,
        );
    }

    pub fn text(
        &mut self,
        x: i64,
        y: i64,
        s: &str,
        size: i64,
        color: u32,
        font: Font,
    ) -> i64 {
        let w = self
            .fb
            .text(x as f32, y as f32, s, size as f32, unpack(color), font);
        (w + 0.5) as i64
    }

    pub fn text_clipped(
        &mut self,
        x: i64,
        y: i64,
        s: &str,
        size: i64,
        color: u32,
        font: Font,
        max_width: i64,
    ) -> i64 {
        let w = self.fb.text_clipped(
            x as f32,
            y as f32,
            s,
            size as f32,
            unpack(color),
            font,
            max_width as f32,
        );
        (w + 0.5) as i64
    }

    pub fn text_right(
        &mut self,
        right_x: i64,
        y: i64,
        s: &str,
        size: i64,
        color: u32,
        font: Font,
    ) -> i64 {
        let w = self.fb.text_right(
            right_x as f32,
            y as f32,
            s,
            size as f32,
            unpack(color),
            font,
        );
        (w + 0.5) as i64
    }

    pub fn text_clipped_right(
        &mut self,
        right_x: i64,
        y: i64,
        s: &str,
        size: i64,
        color: u32,
        font: Font,
        max_width: i64,
    ) -> i64 {
        let w = self.fb.text_clipped_right(
            right_x as f32,
            y as f32,
            s,
            size as f32,
            unpack(color),
            font,
            max_width as f32,
        );
        (w + 0.5) as i64
    }

    pub fn measure(&self, s: &str, size: i64, font: Font) -> i64 {
        (gfx::measure(s, size as f32, font) + 0.5) as i64
    }

    pub fn wrap(&self, s: &str, size: i64, font: Font, max_width: i64) -> Vec<String> {
        gfx::wrap_text(s, size as f32, font, max_width.max(1) as f32)
    }

    pub fn replace_window_buffer(&self, target: &mut FrameBuffer) -> bool {
        if self.fb.width() != target.width() || self.fb.height() != target.height() {
            return false;
        }
        target.replace_with(&self.fb);
        true
    }

    pub fn save_ppm<P: AsRef<std::path::Path>>(&self, path: P) -> std::io::Result<()> {
        self.fb.save_ppm(path)
    }
}
