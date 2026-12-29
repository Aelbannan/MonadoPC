#pragma once

#include "kyoshin/plugin/ocBdat.hpp"

class CFileHandle;

// The texts of items and skills that the shop screens show. PC version: with several players each may have such a screen
// open. The original has one place for the files of all menus, which the other screen would clear or write over, so
// these are copies that stay.
namespace item_texts {

enum File {
    FILE_ITEMS,    // common/jp/bdat_menu_item.bin
    FILE_MESSAGES, // common/jp/bdat_menu_mes.bin
    FILE_COUNT
};

// Whether a screen that opens now has to use the copies.
bool areWanted();

bool isKept(File file);

// Copies the file as it was read. The caller still owns the data of the handle.
void keep(File file, CFileHandle* handle);

// A table of the copies, null if its file is not kept.
BdatHeader* find(const char* name);

} // namespace item_texts
