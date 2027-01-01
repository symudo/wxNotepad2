#pragma once
#ifndef _CARD_MENU_ACTION_HELPER_H_
#define _CARD_MENU_ACTION_HELPER_H_

namespace CardMenuActionHelper {

inline bool IsEditableNoteTarget(
    int itemType,
    bool isFolder,
    int pathId,
    int folderItemType,
    int webCollectionItemType) {
    return !isFolder &&
           pathId > 0 &&
           (itemType == folderItemType || itemType == webCollectionItemType);
}

inline bool IsNoteScopedEditorMenuId(
    int menuId,
    int copyAsTxtId,
    int copyAsMdId,
    int copyWikilinkId,
    int copyNoteUriId,
    int editTagsId) {
    return menuId == copyAsTxtId ||
           menuId == copyAsMdId ||
           menuId == copyWikilinkId ||
           menuId == copyNoteUriId ||
           menuId == editTagsId;
}

inline bool ShouldEnableEditorMenuOffScintilla(
    int menuId,
    int copyAsTxtId,
    int copyAsMdId,
    int copyWikilinkId,
    int copyNoteUriId,
    int editTagsId,
    bool targetIsEditableNote) {
    if (!targetIsEditableNote) {
        return false;
    }
    return IsNoteScopedEditorMenuId(
        menuId,
        copyAsTxtId,
        copyAsMdId,
        copyWikilinkId,
        copyNoteUriId,
        editTagsId);
}

inline bool ShouldEnableItemMenuAction(
    int menuId,
    int targetType,
    int renameId,
    int exportId,
    int restoreId,
    int folderItemType,
    int webCollectionItemType,
    int tagItemType,
    int trashItemType,
    int folderRootType,
    int webCollectionRootType) {
    if (menuId == renameId) {
        return targetType == folderItemType ||
               targetType == tagItemType ||
               targetType == webCollectionItemType;
    }
    if (menuId == exportId) {
        return targetType == folderItemType ||
               targetType == folderRootType ||
               targetType == webCollectionRootType ||
               targetType == webCollectionItemType;
    }
    if (menuId == restoreId) {
        return targetType == trashItemType;
    }
    return targetType == folderItemType ||
           targetType == webCollectionItemType;
}

inline bool ShouldReadNoteFromActiveEditor(
    bool isScintillaPage,
    bool hasEditor,
    bool targetMatchesSelection) {
    return isScintillaPage && hasEditor && targetMatchesSelection;
}

inline bool ShouldPreserveCardViewAfterMove(
    bool isCardViewPage,
    bool targetMatchesSelection) {
    return isCardViewPage && !targetMatchesSelection;
}

} // namespace CardMenuActionHelper

#endif
