#include <algorithm>
#include <csetjmp>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <jpeglib.h>
#include <png.h>
#include <webp/decode.h>
#include "img.h"

#define PIXELS_MAX (12 * 1000 * 1000)

struct Trap { jpeg_error_mgr base; jmp_buf back; };
static void broken(j_common_ptr c) { longjmp(((Trap *)c->err)->back, 1); }
static void quiet(j_common_ptr) {}

static Image from_jpeg(const std::string &data) {
    Image out;
    jpeg_decompress_struct c;
    Trap trap;
    std::vector<uint8_t> line;
    c.err = jpeg_std_error(&trap.base);
    trap.base.error_exit = broken;
    trap.base.output_message = quiet;
    if (setjmp(trap.back)) { jpeg_destroy_decompress(&c); return Image(); }
    jpeg_create_decompress(&c);
    jpeg_mem_src(&c, (const unsigned char *)data.data(), data.size());
    jpeg_read_header(&c, TRUE);
    c.out_color_space = JCS_RGB;
    // big photos are shrunk while decoding
    c.scale_num = 1;
    c.scale_denom = 1;
    while (c.scale_denom < 8 && std::min(c.image_width, c.image_height) / (c.scale_denom * 2) >= 400) c.scale_denom *= 2;
    jpeg_start_decompress(&c);
    if ((long long)c.output_width * c.output_height <= PIXELS_MAX && c.output_components == 3) {
        out.w = c.output_width;
        out.h = c.output_height;
        out.rgba.resize((size_t)out.w * out.h * 4);
        line.resize((size_t)out.w * 3);
        while (c.output_scanline < c.output_height) {
            uint8_t *d = &out.rgba[(size_t)c.output_scanline * out.w * 4];
            JSAMPROW row = line.data();
            if (jpeg_read_scanlines(&c, &row, 1) != 1) break;
            for (int x = 0; x < out.w; x++) {
                d[x * 4] = line[x * 3];
                d[x * 4 + 1] = line[x * 3 + 1];
                d[x * 4 + 2] = line[x * 3 + 2];
                d[x * 4 + 3] = 255;
            }
        }
        jpeg_finish_decompress(&c);
    }
    jpeg_destroy_decompress(&c);
    return out;
}

static Image from_png(const std::string &data) {
    Image out;
    png_image p;
    std::memset(&p, 0, sizeof p);
    p.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_memory(&p, data.data(), data.size())) return out;
    p.format = PNG_FORMAT_RGBA;
    if ((long long)p.width * p.height > PIXELS_MAX) { png_image_free(&p); return out; }
    out.rgba.resize(PNG_IMAGE_SIZE(p));
    if (!png_image_finish_read(&p, nullptr, out.rgba.data(), 0, nullptr)) return Image();
    out.w = p.width;
    out.h = p.height;
    return out;
}

static Image from_webp(const std::string &data) {
    Image out;
    int w = 0, h = 0;
    const uint8_t *d = (const uint8_t *)data.data();
    if (!WebPGetInfo(d, data.size(), &w, &h) || (long long)w * h > PIXELS_MAX) return out;
    out.rgba.resize((size_t)w * h * 4);
    if (!WebPDecodeRGBAInto(d, data.size(), out.rgba.data(), out.rgba.size(), w * 4)) return Image();
    out.w = w;
    out.h = h;
    return out;
}

Image img_decode(const std::string &data) {
    if (data.size() < 12) return Image();
    if ((uint8_t)data[0] == 0xFF && (uint8_t)data[1] == 0xD8) return from_jpeg(data);
    if (!data.compare(1, 3, "PNG")) return from_png(data);
    if (!data.compare(0, 4, "RIFF") && !data.compare(8, 4, "WEBP")) return from_webp(data);
    return Image();
}

Image img_square(const Image &in, int side) {
    Image out;
    if (!in.ok()) return out;
    int cut = std::min(in.w, in.h), left = (in.w - cut) / 2, top = (in.h - cut) / 2;
    out.w = out.h = side;
    out.rgba.resize((size_t)side * side * 4);
    for (int y = 0; y < side; y++) {
        int y0 = top + y * cut / side, y1 = std::max(y0 + 1, top + (y + 1) * cut / side);
        for (int x = 0; x < side; x++) {
            int x0 = left + x * cut / side, x1 = std::max(x0 + 1, left + (x + 1) * cut / side);
            unsigned sum[4] = {0, 0, 0, 0}, n = 0;
            for (int j = y0; j < y1; j++)
                for (int i = x0; i < x1; i++, n++)
                    for (int k = 0; k < 4; k++) sum[k] += in.rgba[((size_t)j * in.w + i) * 4 + k];
            for (int k = 0; k < 4; k++) out.rgba[((size_t)y * side + x) * 4 + k] = (uint8_t)(sum[k] / n);
        }
    }
    return out;
}

std::string img_jpeg(const Image &in, int quality) {
    if (!in.ok()) return "";
    jpeg_compress_struct c;
    Trap trap;
    unsigned char *mem = nullptr;
    unsigned long size = 0;
    std::vector<uint8_t> line((size_t)in.w * 3);
    c.err = jpeg_std_error(&trap.base);
    trap.base.error_exit = broken;
    trap.base.output_message = quiet;
    if (setjmp(trap.back)) { jpeg_destroy_compress(&c); free(mem); return ""; }
    jpeg_create_compress(&c);
    jpeg_mem_dest(&c, &mem, &size);
    c.image_width = in.w;
    c.image_height = in.h;
    c.input_components = 3;
    c.in_color_space = JCS_RGB;
    jpeg_set_defaults(&c);
    jpeg_set_quality(&c, quality, TRUE);
    jpeg_start_compress(&c, TRUE);
    while (c.next_scanline < c.image_height) {
        const uint8_t *s = &in.rgba[(size_t)c.next_scanline * in.w * 4];
        for (int x = 0; x < in.w; x++) {                     // see-through parts turn white
            unsigned a = s[x * 4 + 3];
            for (int k = 0; k < 3; k++) line[x * 3 + k] = (uint8_t)((s[x * 4 + k] * a + 255 * (255 - a)) / 255);
        }
        JSAMPROW row = line.data();
        jpeg_write_scanlines(&c, &row, 1);
    }
    jpeg_finish_compress(&c);
    jpeg_destroy_compress(&c);
    std::string out((const char *)mem, size);
    free(mem);
    return out;
}
