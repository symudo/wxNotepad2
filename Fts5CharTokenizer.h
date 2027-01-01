#pragma once

#include <sqlite3.h>
#include <cstddef>

typedef struct fts5_api fts5_api;
typedef struct Fts5Tokenizer Fts5Tokenizer;
typedef struct fts5_tokenizer fts5_tokenizer;

inline int isDelimiter(const char* p, int nBytes) {
    if (nBytes < 1) return 0;
    unsigned char c = static_cast<unsigned char>(p[0]);
    return (c == ' ' || c == '\r' || c == '\t' || c == '\n');
}

inline int isUtf8StartByte(unsigned char c) {
    return (c & 0xC0) != 0x80;
}

inline int utf8CharLen(const char* p, int nBytes) {
    if (nBytes == 0) return 0;
    unsigned char c = static_cast<unsigned char>(p[0]);
    if (c < 0x80) return 1;
    if ((c & 0xE0) == 0xC0 && nBytes >= 2) return 2;
    if ((c & 0xF0) == 0xE0 && nBytes >= 3) return 3;
    if ((c & 0xF8) == 0xF0 && nBytes >= 4) return 4;
    return 1;
}

inline fts5_api* fts5_api_from_db(sqlite3* db) {
    fts5_api* pRet = nullptr;
    sqlite3_stmt* pStmt = nullptr;

    if (SQLITE_OK == sqlite3_prepare_v2(db, "SELECT fts5(?1)", -1, &pStmt, nullptr)) {
        sqlite3_bind_pointer(pStmt, 1, static_cast<void*>(&pRet), "fts5_api_ptr", nullptr);
        sqlite3_step(pStmt);
        sqlite3_finalize(pStmt);
    }
    return pRet;
}

inline int charTokenize(
    Fts5Tokenizer* pTokenizer,
    void* pCtx,
    int flags,
    const char* pText,
    int nText,
    int (*xToken)(void* pCtx, int tflags, const char* pToken, int nToken, int iStart, int iEnd)
) {
    (void)pTokenizer;
    (void)flags;
    int i = 0;
    while (i < nText) {
        while (i < nText && !isUtf8StartByte(static_cast<unsigned char>(pText[i]))) {
            i++;
        }
        if (i >= nText) break;

        int nCharBytes = utf8CharLen(pText + i, nText - i);
        if (nCharBytes == 0) break;

        if (!isDelimiter(pText + i, nCharBytes)) {
            int rc = xToken(pCtx, 0, pText + i, nCharBytes, i, i + nCharBytes);
            if (rc != SQLITE_OK) return rc;
        }
        i += nCharBytes;
    }
    return SQLITE_OK;
}

inline int charCreate(void* pUnused, const char** azArg, int nArg, Fts5Tokenizer** ppOut) {
    (void)pUnused;
    (void)azArg;
    (void)nArg;
    *ppOut = static_cast<Fts5Tokenizer*>(sqlite3_malloc(sizeof(void*)));
    if (*ppOut == nullptr) return SQLITE_NOMEM;
    return SQLITE_OK;
}

inline void charDelete(Fts5Tokenizer* pTokenizer) {
    sqlite3_free(pTokenizer);
}

inline int register_char_tokenizer(sqlite3* db, char** pzErrMsg) {
    static fts5_tokenizer charTokenizerModule = {
        charCreate,
        charDelete,
        charTokenize
    };

    fts5_api* pFts5Api = fts5_api_from_db(db);
    if (pFts5Api == nullptr) {
        if (pzErrMsg) {
            *pzErrMsg = sqlite3_mprintf("Failed to get fts5_api");
        }
        return SQLITE_ERROR;
    }

    int rc = pFts5Api->xCreateTokenizer(
        pFts5Api,
        "char",
        nullptr,
        &charTokenizerModule,
        nullptr
    );
    if (rc != SQLITE_OK) {
        if (pzErrMsg) {
            *pzErrMsg = sqlite3_mprintf("Failed to register char tokenizer: %s", sqlite3_errmsg(db));
        }
        return rc;
    }

    return SQLITE_OK;
}
