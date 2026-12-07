// MenuQue (OBSE_Kyoma_MenuQue 16b) built in as an OBSE extension: the calls the game makes into it.
// The commands themselves live in MenuQue.cpp and register through OBSE_REGISTER_EXTENSION.
#pragma once

#include "Types.h"

class Tile;
class EditableTextField;

namespace MenuQueHooks
{
    // OBSEHooks::OnFrame: open/close polling of the menu list and dispatch of the queued menu events.
    void OnFrame();
    // InterfaceManager, before Menu::DoClick / DoEnter: queues OnClick / OnMouseover for the handlers.
    void OnClick(Tile* apTarget);
    void OnMouseover(Tile* apTarget);
    // GenericMenu::DoClick, first: records the button for GetGenericButtonPressed; true keeps the menu open
    // (ShowGenericMenu with a closing id other than this one).
    bool OnGenericClick(Tile* apMenuTile, SInt32 aiID);
    // InterfaceManager, after strings.xml: reads Data\Menus\Strings\*.xml under the strings root.
    void LoadStrings(Tile* apStringRoot);
    // EditableTextField::SetEditing and its destructor (IsTextEditInUse, GetTextEditString).
    void OnTextEditing(EditableTextField* apField, bool abEditing);
}
