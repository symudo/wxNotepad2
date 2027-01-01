#pragma once

#include <cstdint>
#include <memory>
#include <utility>
#include <vector>
#include <wx/event.h>
#include <wx/string.h>

#include "MyCardViewPanel.h"

struct NoteContentPayload {
    uint64_t generation = 0;
    int pathID = -1;
    int noteID = -1;
    int pathID = -1;
    int itemType = 0;
    bool isFolder = false;
    int indicatorState = 0;
    wxString content;
    std::vector<uint32_t> styleData;
};

class ShowNoteContentEvent : public wxEvent {
public:
    ShowNoteContentEvent(wxEventType eventType, int winid,
                         std::shared_ptr<NoteContentPayload> payload)
        : wxEvent(winid, eventType),
          m_payload(std::move(payload)) {}

    ShowNoteContentEvent(const ShowNoteContentEvent& other) = default;

    wxEvent* Clone() const override {
        return new ShowNoteContentEvent(*this);
    }

    const std::shared_ptr<NoteContentPayload>& GetPayload() const { return m_payload; }
    uint64_t GetGeneration() const { return m_payload ? m_payload->generation : 0; }
    int GetPathID() const { return m_payload ? m_payload->pathID : -1; }
    int GetNoteID() const { return m_payload ? m_payload->noteID : -1; }
    int GetPathID() const { return m_payload ? m_payload->pathID : -1; }
    int GetItemType() const { return m_payload ? m_payload->itemType : 0; }
    bool IsFolder() const { return m_payload ? m_payload->isFolder : false; }
    int GetIndicatorState() const { return m_payload ? m_payload->indicatorState : 0; }

private:
    std::shared_ptr<NoteContentPayload> m_payload;
};

class ShowFolderContentEvent : public wxEvent {
public:
    ShowFolderContentEvent(wxEventType eventType, int winid,
                           uint64_t generation,
                           std::shared_ptr<std::vector<CardData>> cards,
                           CardViewContext context = CardViewContext{})
        : wxEvent(winid, eventType),
          m_generation(generation),
          m_cards(std::move(cards)),
          m_context(std::move(context)) {}

    ShowFolderContentEvent(const ShowFolderContentEvent& other) = default;

    wxEvent* Clone() const override {
        return new ShowFolderContentEvent(*this);
    }

    uint64_t GetGeneration() const { return m_generation; }
    const std::shared_ptr<std::vector<CardData>>& GetCards() const { return m_cards; }
    const CardViewContext& GetContext() const { return m_context; }

private:
    uint64_t m_generation = 0;
    std::shared_ptr<std::vector<CardData>> m_cards;
    CardViewContext m_context;
};

// 由 TreeCtrl 发送，携带 RAII 负载与选择代际号，分别显示笔记编辑器内容与文件夹卡片视图
wxDECLARE_EVENT(EVT_SHOW_NOTE_CONTENT, ShowNoteContentEvent);
wxDECLARE_EVENT(EVT_SHOW_FOLDER_CONTENT, ShowFolderContentEvent);
wxDECLARE_EVENT(EVT_CARD_LEFT_DCLICK, wxCommandEvent);//MyCard中双击
wxDECLARE_EVENT(EVT_CARD_CONTEXT_MENU, wxContextMenuEvent);//MyCard中右键菜单
wxDECLARE_EVENT(EVT_HTTP_REQUEST, wxThreadEvent);