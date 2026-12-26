#include <stdio.h>
#include <string.h>

#include <3ds.h>

#include "uitask.h"
#include "../resources.h"
#include "../../core/core.h"

static void task_trim_meta_field(char* output, const char* text, float scale, float width, float height) {
    size_t low = 0;
    size_t high = strlen(text);
    size_t best = 0;
    while(low < high) {
        size_t middle = low + (high - low) / 2;
        string_copy_utf8(output, text, middle + 1);
        size_t length = strlen(output);
        memcpy(output + length, "…", sizeof("…"));
        float measuredHeight;
        screen_get_string_size_wrap(NULL, &measuredHeight, output, scale, scale, width);
        if(measuredHeight <= height) {
            best = length;
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    memcpy(output, text, best);
    memcpy(output + best, "…", sizeof("…"));
}

void task_draw_meta_info(ui_view* view, void* data, float x1, float y1, float x2, float y2) {
    meta_info* info = (meta_info*) data;

    u32 metaInfoBoxShadowWidth;
    u32 metaInfoBoxShadowHeight;
    screen_get_texture_size(&metaInfoBoxShadowWidth, &metaInfoBoxShadowHeight, TEXTURE_META_INFO_BOX_SHADOW);

    float metaInfoBoxShadowX = x1 + (x2 - x1 - metaInfoBoxShadowWidth) / 2;
    float metaInfoBoxShadowY = y1 + (y2 - y1) / 4 - metaInfoBoxShadowHeight / 2;
    screen_draw_texture(TEXTURE_META_INFO_BOX_SHADOW, metaInfoBoxShadowX, metaInfoBoxShadowY, metaInfoBoxShadowWidth, metaInfoBoxShadowHeight);

    u32 metaInfoBoxWidth;
    u32 metaInfoBoxHeight;
    screen_get_texture_size(&metaInfoBoxWidth, &metaInfoBoxHeight, TEXTURE_META_INFO_BOX);

    float metaInfoBoxX = x1 + (x2 - x1 - metaInfoBoxWidth) / 2;
    float metaInfoBoxY = y1 + (y2 - y1) / 4 - metaInfoBoxHeight / 2;
    screen_draw_texture(TEXTURE_META_INFO_BOX, metaInfoBoxX, metaInfoBoxY, metaInfoBoxWidth, metaInfoBoxHeight);

    if(info->texture != 0) {
        u32 iconWidth;
        u32 iconHeight;
        screen_get_texture_size(&iconWidth, &iconHeight, info->texture);

        float iconX = metaInfoBoxX + (64 - iconWidth) / 2;
        float iconY = metaInfoBoxY + (metaInfoBoxHeight - iconHeight) / 2;
        screen_draw_texture(info->texture, iconX, iconY, iconWidth, iconHeight);
    }

    float metaTextX = metaInfoBoxX + 64;

    float textWidth = metaInfoBoxX + metaInfoBoxWidth - 8 - metaTextX;
    float textHeight = (float) metaInfoBoxHeight - 4;
    const char* fields[] = {info->shortDescription, info->longDescription, info->publisher};
    int count = 0;
    for(int i = 0; i < 3; i++) {
        if(fields[i][0] != '\0') {
            fields[count++] = fields[i];
        }
    }
    if(count == 0 || textWidth <= 0 || textHeight <= 0) {
        return;
    }

    float scale = 0.5f;
    float heights[3];
    float totalHeight;
    for(int step = 0; step <= 2; step++) {
        scale = (10 - step) / 20.0f;
        totalHeight = (count - 1) * 2;
        for(int i = 0; i < count; i++) {
            screen_get_string_size_wrap(NULL, &heights[i], fields[i], scale, scale, textWidth);
            totalHeight += heights[i];
        }
        if(totalHeight <= textHeight) {
            break;
        }
    }

    char shortened[3][sizeof(info->longDescription) + sizeof("…")];
    if(totalHeight > textHeight) {
        float lineHeight = screen_get_font_height(scale);
        float spareHeight = textHeight - (count - 1) * 2 - count * lineHeight;
        if(spareHeight < 0) {
            return;
        }
        for(int i = 0; i < count; i++) {
            float fieldHeight = lineHeight + spareHeight;
            if(heights[i] > fieldHeight) {
                task_trim_meta_field(shortened[i], fields[i], scale, textWidth, fieldHeight);
                fields[i] = shortened[i];
                totalHeight -= heights[i];
                screen_get_string_size_wrap(NULL, &heights[i], fields[i], scale, scale, textWidth);
                totalHeight += heights[i];
            }
            spareHeight -= heights[i] - lineHeight;
        }
    }

    float textY = metaInfoBoxY + (metaInfoBoxHeight - totalHeight) / 2;
    for(int i = 0; i < count; i++) {
        screen_draw_string_wrap(fields[i], metaTextX, textY, scale, scale, COLOR_TEXT, false, metaTextX + textWidth);
        textY += heights[i] + 2;
    }
}

static void task_draw_details(const char* text, float x1, float y1, float x2, float y2) {
    float width;
    float height;
    screen_get_string_size(&width, &height, text, 1.0f, 1.0f);
    float y = y1 + (y2 - y1) / 2 - 8;
    float availableWidth = x2 - x1 - 8;
    float availableHeight = y2 - y - 2;
    if(availableWidth <= 0 || availableHeight <= 0) {
        return;
    }
    float scale = 0.5f;
    if(width * scale > availableWidth) {
        scale = availableWidth / width;
    }
    if(height * scale > availableHeight) {
        scale = availableHeight / height;
    }
    screen_draw_string(text, x1 + (x2 - x1 - width * scale) / 2, y, scale, scale, COLOR_TEXT, true);
}

void task_draw_ext_save_data_info(ui_view* view, void* data, float x1, float y1, float x2, float y2) {
    ext_save_data_info* info = (ext_save_data_info*) data;

    if(info->hasMeta) {
        task_draw_meta_info(view, &info->meta, x1, y1, x2, y2);
    }

    char infoText[512];

    snprintf(infoText, sizeof(infoText),
             "追加データID: %016llX\n"
                     "共有: %s",
             info->extSaveDataId,
             info->shared ? "はい" : "いいえ");

    task_draw_details(infoText, x1, y1, x2, y2);
}

void task_draw_file_info(ui_view* view, void* data, float x1, float y1, float x2, float y2) {
    file_info* info = (file_info*) data;

    char infoText[512];
    size_t infoTextPos = 0;
    char displayName[49];

    if(strlen(info->name) > 48) {
        string_copy_utf8(displayName, info->name, 46);
        infoTextPos += snprintf(infoText + infoTextPos, sizeof(infoText) - infoTextPos, "名前: %s...\n", displayName);
    } else {
        string_copy_utf8(displayName, info->name, sizeof(displayName));
        infoTextPos += snprintf(infoText + infoTextPos, sizeof(infoText) - infoTextPos, "名前: %s\n", displayName);
    }

    infoTextPos += snprintf(infoText + infoTextPos, sizeof(infoText) - infoTextPos, "属性: ");

    if(info->attributes & (FS_ATTRIBUTE_DIRECTORY | FS_ATTRIBUTE_HIDDEN | FS_ATTRIBUTE_ARCHIVE | FS_ATTRIBUTE_READ_ONLY)) {
        bool needsSeparator = false;

        if(info->attributes & FS_ATTRIBUTE_DIRECTORY) {
            infoTextPos += snprintf(infoText + infoTextPos, sizeof(infoText) - infoTextPos, "フォルダー");
            needsSeparator = true;
        }

        if(info->attributes & FS_ATTRIBUTE_HIDDEN) {
            if(needsSeparator) {
                infoTextPos += snprintf(infoText + infoTextPos, sizeof(infoText) - infoTextPos, ", ");
            }

            infoTextPos += snprintf(infoText + infoTextPos, sizeof(infoText) - infoTextPos, "非表示");
            needsSeparator = true;
        }

        if(info->attributes & FS_ATTRIBUTE_ARCHIVE) {
            if(needsSeparator) {
                infoTextPos += snprintf(infoText + infoTextPos, sizeof(infoText) - infoTextPos, ", ");
            }

            infoTextPos += snprintf(infoText + infoTextPos, sizeof(infoText) - infoTextPos, "アーカイブ");
            needsSeparator = true;
        }

        if(info->attributes & FS_ATTRIBUTE_READ_ONLY) {
            if(needsSeparator) {
                infoTextPos += snprintf(infoText + infoTextPos, sizeof(infoText) - infoTextPos, ", ");
            }

            infoTextPos += snprintf(infoText + infoTextPos, sizeof(infoText) - infoTextPos, "読み取り専用");
            needsSeparator = true;
        }
    } else {
        infoTextPos += snprintf(infoText + infoTextPos, sizeof(infoText) - infoTextPos, "なし");
    }

    infoTextPos += snprintf(infoText + infoTextPos, sizeof(infoText) - infoTextPos, "\n");

    if(!(info->attributes & FS_ATTRIBUTE_DIRECTORY)) {
        infoTextPos += snprintf(infoText + infoTextPos, sizeof(infoText) - infoTextPos, "サイズ: %.2f %s\n",
                                ui_get_display_size(info->size), ui_get_display_size_units(info->size));

        if(info->isCia && info->ciaInfo.loaded) {
            char regionString[64];

            if(info->ciaInfo.hasMeta) {
                task_draw_meta_info(view, &info->ciaInfo.meta, x1, y1, x2, y2);

                smdh_region_to_string(regionString, info->ciaInfo.meta.region, sizeof(regionString));
            } else {
                snprintf(regionString, sizeof(regionString), "不明");
            }

            infoTextPos += snprintf(infoText + infoTextPos, sizeof(infoText) - infoTextPos,
                                    "タイトルID: %016llX\n"
                                            "バージョン: %hu (%d.%d.%d)\n"
                                            "リージョン: %s\n"
                                            "使用容量: %.2f %s",
                                    info->ciaInfo.titleId,
                                    info->ciaInfo.version, (info->ciaInfo.version >> 10) & 0x3F, (info->ciaInfo.version >> 4) & 0x3F, info->ciaInfo.version & 0xF,
                                    regionString,
                                    ui_get_display_size(info->ciaInfo.installedSize),
                                    ui_get_display_size_units(info->ciaInfo.installedSize));
        } else if(info->isTicket && info->ticketInfo.loaded) {
            infoTextPos += snprintf(infoText + infoTextPos, sizeof(infoText) - infoTextPos, "チケットID: %016llX", info->ticketInfo.titleId);
        }
    }

    task_draw_details(infoText, x1, y1, x2, y2);
}

void task_draw_pending_title_info(ui_view* view, void* data, float x1, float y1, float x2, float y2) {
    pending_title_info* info = (pending_title_info*) data;

    char infoText[512];

    snprintf(infoText, sizeof(infoText),
             "未完了タイトルID: %016llX\n"
                     "保存先: %s\n"
                     "バージョン: %hu (%d.%d.%d)",
             info->titleId,
             info->mediaType == MEDIATYPE_NAND ? "NAND" : info->mediaType == MEDIATYPE_SD ? "SDカード" : "ゲームカード",
             info->version, (info->version >> 10) & 0x3F, (info->version >> 4) & 0x3F, info->version & 0xF);

    task_draw_details(infoText, x1, y1, x2, y2);
}

void task_draw_system_save_data_info(ui_view* view, void* data, float x1, float y1, float x2, float y2) {
    system_save_data_info* info = (system_save_data_info*) data;

    char infoText[512];

    snprintf(infoText, sizeof(infoText), "システムセーブID: %08lX", info->systemSaveDataId);

    task_draw_details(infoText, x1, y1, x2, y2);
}

void task_draw_ticket_info(ui_view* view, void* data, float x1, float y1, float x2, float y2) {
    ticket_info* info = (ticket_info*) data;

    if(info->loaded) {
        char infoText[512];

        snprintf(infoText, sizeof(infoText), "タイトルID: %016llX", info->titleId);

        task_draw_details(infoText, x1, y1, x2, y2);
    }
}

void task_draw_title_info(ui_view* view, void* data, float x1, float y1, float x2, float y2) {
    title_info* info = (title_info*) data;

    char regionString[64];

    if(info->hasMeta) {
        task_draw_meta_info(view, &info->meta, x1, y1, x2, y2);

        smdh_region_to_string(regionString, info->meta.region, sizeof(regionString));
    } else {
        snprintf(regionString, sizeof(regionString), "不明");
    }

    char infoText[512];

    snprintf(infoText, sizeof(infoText),
             "タイトルID: %016llX\n"
                     "保存先: %s\n"
                     "バージョン: %hu (%d.%d.%d)\n"
                     "製品コード: %s\n"
                     "リージョン: %s\n"
                     "サイズ: %.2f %s",
             info->titleId,
             info->mediaType == MEDIATYPE_NAND ? "NAND" : info->mediaType == MEDIATYPE_SD ? "SDカード" : "ゲームカード",
             info->version, (info->version >> 10) & 0x3F, (info->version >> 4) & 0x3F, info->version & 0xF,
             info->productCode,
             regionString,
             ui_get_display_size(info->installedSize), ui_get_display_size_units(info->installedSize));

    task_draw_details(infoText, x1, y1, x2, y2);
}
