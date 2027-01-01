#include "pch.h"
#include "events.h"

wxDEFINE_EVENT(EVT_SHOW_NOTE_CONTENT, ShowNoteContentEvent);
wxDEFINE_EVENT(EVT_SHOW_FOLDER_CONTENT, ShowFolderContentEvent);

wxDEFINE_EVENT(EVT_CARD_LEFT_DCLICK, wxCommandEvent);
wxDEFINE_EVENT(EVT_CARD_CONTEXT_MENU, wxContextMenuEvent);
wxDEFINE_EVENT(EVT_HTTP_REQUEST, wxThreadEvent);