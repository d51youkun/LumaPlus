#pragma once
#include <stdint.h>
#include <stddef.h>

typedef void (*conv_progress_cb)(void *user, int percent, const char *phase);

typedef struct {
    char name[256];        // 拡張子なしの名前
    uint64_t title_id;
    uint32_t unique_id;
    int has_smdh;
    int has_romfs;
    uint32_t romfs_size;
    uint32_t code_size;
} conv_info;

// 3dsxを検査して情報を返す。成功0、失敗-1(errに日本語メッセージ)
int conv_inspect(const char *path, conv_info *info, char *err, size_t errlen);

// 3dsxをCIAに変換してout_pathへ書く。成功0、失敗-1
int conv_convert(const char *in_path, const char *out_path,
                 conv_progress_cb cb, void *user, char *err, size_t errlen);
