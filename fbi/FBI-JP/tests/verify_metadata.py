import ctypes
import re
import struct


def metadata_host(root):
    screen = (root / "source/core/screen.c").read_text(encoding="utf-8")
    sizing = screen[screen.index("void screen_get_string_size("):screen.index("static void screen_draw_string_internal(")]
    header = (root / "source/fbi/task/uitask.h").read_text(encoding="utf-8")
    types = header[header.index("typedef struct ui_view_s"):header.index("void task_draw_meta_info(")]
    source = (root / "source/fbi/task/uitask.c").read_text(encoding="utf-8")
    layout = source[source.index("static void task_trim_meta_field("):source.index("void task_draw_ext_save_data_info(")]
    ui = (root / "source/core/ui/ui.c").read_text(encoding="utf-8")
    bars = ui[ui.index("static float ui_bar_text_scale("):ui.index("static void ui_draw_bottom(")]
    texture_sizes = []
    for texture, number in re.findall(r"#define TEXTURE_(\w+) (\d+)", (root / "source/fbi/resources.h").read_text()):
        name = re.sub(r"(BATTERY|WIFI)_(\d)", r"\1\2", texture).lower()
        size = struct.unpack_from(">II", (root / "romfs" / (name + ".png")).read_bytes(), 16)
        texture_sizes.append(f"[{number}] = {{{size[0]}, {size[1]}}}")
    resources = (root / "source/fbi/resources.h").read_text().replace("#pragma once", "")
    sizes = "static const u32 sizes[][2] = {" + ",".join(texture_sizes) + "};\n"
    return sizing + types + resources + sizes + r"""
#include <math.h>
#include <stdio.h>
#include <time.h>
#define COLOR_TEXT 0
typedef struct { char text[1024]; float x, y, width, height, scale; } MetaDraw;
static MetaDraw* draw;
static void screen_get_texture_size(u32* w, u32* h, u32 id) {
    *w = sizes[id][0];
    *h = sizes[id][1];
}
static float icon_edges[4];
static void screen_draw_texture(u32 id, float x, float y, float width, float height) {
    if(id >= TEXTURE_BATTERY_CHARGING) {
        unsigned index = id >= TEXTURE_WIFI_DISCONNECTED ? 0 : 2;
        icon_edges[index] = x;
        icon_edges[index + 1] = x + width;
    }
}
static void screen_draw_string_wrap(const char* s, float x, float y, float sx, float sy, u32 color, bool center, float end) {
    string_copy_utf8(draw->text, s, sizeof(draw->text));
    draw->x = x; draw->y = y; draw->scale = sx;
    if(end > x) screen_get_string_size_wrap(&draw->width, &draw->height, s, sx, sy, end - x);
    else screen_get_string_size(&draw->width, &draw->height, s, sx, sy);
    draw++;
}
static void screen_draw_string(const char* s, float x, float y, float sx, float sy, u32 color, bool center) {
    screen_draw_string_wrap(s, x, y, sx, sy, color, center, x);
}
""" + layout + r"""
int draw_metadata(const char* title, const char* description, const char* publisher, const char* details, MetaDraw* out) {
    meta_info metadata = {0};
    string_copy_utf8(metadata.shortDescription, title, sizeof(metadata.shortDescription));
    string_copy_utf8(metadata.longDescription, description, sizeof(metadata.longDescription));
    string_copy_utf8(metadata.publisher, publisher, sizeof(metadata.publisher));
    draw = out;
    task_draw_meta_info(NULL, &metadata, 0, 20, 400, 220);
    task_draw_details(details, 0, 20, 400, 220);
    return draw - out;
}
#define GFX_TOP 0
#define TOP_SCREEN_WIDTH 400
#define TOP_SCREEN_HEIGHT 240
#define R_SUCCEEDED(result) ((result) == 0)
#define FBI_JA_VERSION fixture_version
typedef uint64_t u64;
typedef struct { u32 freeClusters, clusterSize; } FS_ArchiveResource;
enum { SYSTEM_MEDIATYPE_SD, SYSTEM_MEDIATYPE_CTR_NAND, SYSTEM_MEDIATYPE_TWL_NAND, SYSTEM_MEDIATYPE_TWL_PHOTO };
struct ui_view_s { void* data; void (*drawTop)(ui_view*, void*, float, float, float, float); };
static const char* fixture_version;
static int ui_fade_alpha;
static u64 ui_free_space_last_update;
static char ui_free_space_buffer[128];
static void screen_select(int id) {}
static void screen_set_base_alpha(u8 alpha) {}
static int PTMU_GetBatteryChargeState(u8* state) { *state = 1; return 0; }
static int PTMU_GetBatteryLevel(u8* level) { *level = 3; return 0; }
static int ACU_GetWifiStatus(u32* status) { *status = 1; return 0; }
static int osGetWifiStrength(void) { return 3; }
static u64 osGetTime(void) { return 0; }
static int FSUSER_GetArchiveResource(FS_ArchiveResource* out, int id) { return -1; }
""" + ui[ui.index("double ui_get_display_size("):] + bars + r"""
int draw_bars(const char* version, const char* freeSpace, MetaDraw* out, float* edges) {
    ui_view view = {0};
    fixture_version = version;
    string_copy_utf8(ui_free_space_buffer, freeSpace, sizeof(ui_free_space_buffer));
    draw = out;
    ui_draw_top(&view);
    memcpy(edges, icon_edges, sizeof(icon_edges));
    return draw - out;
}
"""


def check_metadata(library):
    class Draw(ctypes.Structure):
        _fields_ = [("text", ctypes.c_char * 1024)] + [
            (key, ctypes.c_float) for key in ("x", "y", "width", "height", "scale")
        ]

    library.draw_bars.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.POINTER(Draw), ctypes.POINTER(ctypes.c_float)]
    library.draw_metadata.argtypes = [ctypes.c_char_p] * 4 + [ctypes.POINTER(Draw)]
    details = "名前: 長い.cia\n属性: アーカイブ\nサイズ: 5 MiB\nタイトルID: 0000000000000000\nバージョン: 1\nリージョン: 日本\n使用容量: 5 MiB"
    samples = [
        ("ゲーム", "冒険のお話", "発売元"),
        ("短いタイトル", "二行の\n説明", ""),
        ("", "", "発売元"),
        ("", "", ""),
        ("長い題名" * 16, "非常に長い説明" * 20, "出版社" * 20),
        ("お題\n" * 20, "あ\n" * 60, "🎵音楽会社" * 12),
    ]
    for cell_height in (24, 30, 32):
        library.set_font_cell_height(ctypes.c_float(cell_height))
        for index, fields in enumerate(samples):
            draws = (Draw * 4)()
            count = library.draw_metadata(*(s.encode() for s in fields), details.encode(), draws)
            expected = [s for s in fields if s]
            assert count == len(expected) + 1
            bottom = 38
            for original, item in zip(expected, draws):
                actual = item.text.decode()
                assert actual == original or actual.endswith("…") and original.startswith(actual[:-1])
                assert item.x >= 104 and item.x + item.width <= 352.001
                assert item.y >= bottom - 0.001 and item.y + item.height <= 102.001
                bottom = item.y + item.height + 2
                if index < 4:
                    assert actual == original
                    if index == 0 and cell_height == 30:
                        assert item.scale == 0.5
            if index >= 4:
                assert any(item.text.decode().endswith("…") for item in draws[:count - 1])
            info = draws[count - 1]
            assert info.text.decode() == details and info.y >= bottom
            assert info.x >= 4 and info.x + info.width <= 396.001
            assert info.y + info.height <= 218.001

        draws = (Draw * 4)()
        wide = "名前: " + "幅" * 60
        library.draw_metadata(b"", b"", b"", wide.encode(), draws)
        assert draws[0].text.decode() == wide
        assert draws[0].x >= 3.999 and draws[0].x + draws[0].width <= 396.001
        for version in ("2.6.1-ja.4", "2.6.1-ja.4+20261122"):
            for free_space in ("SD: 4.0 GiB", "SD: 119.5 GiB, CTR NAND: 728.5 MiB, TWL NAND: 15.3 MiB, DSi写真: 32.8 MiB"):
                edges = (ctypes.c_float * 4)()
                assert library.draw_bars(version.encode(), free_space.encode(), draws, edges) == 3
                title, clock, footer = draws[:3]
                assert title.text.decode() == "FBI 日本語版 " + version
                assert re.fullmatch(rb"\d{4}/\d{2}/\d{2} \d{2}:\d{2}:\d{2}", clock.text)
                assert tuple(edges) == (347, 367, 371, 398)
                assert title.x >= 2 and title.x + title.width + 6 <= clock.x + 0.001
                assert clock.x + clock.width + 6 <= edges[0] + 0.001
                assert all(item.y >= 0.999 and item.y + item.height <= 19.001 for item in (title, clock))
                assert footer.text.decode() == free_space
                assert footer.x >= 2 and footer.x + footer.width <= 398.001
                assert footer.y >= 220.999 and footer.y + footer.height <= 239.001
    library.set_font_cell_height(ctypes.c_float(30))
