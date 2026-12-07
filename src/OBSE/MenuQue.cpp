#include "OBSE/obse_prefix.h"
// MenuQue 16b (Kyoma's "OBSE_Kyoma_MenuQue" plugin) rebuilt as a built-in OBSE extension.
// The opcodes and parameter lists are MenuQue's (docs/menuque/komendy.md), so scripts compiled against the
// original plugin run unchanged. Commands the supported mods don't use are registered with their signature and
// return a neutral value; see docs/menuque/analiza.md for what is implemented.
//
// Tile paths ("a\b#2\#1\trait"): "name" is the first child with that name (as OBSE's GetMenuFloatValue),
// "name#n" / "#n" the n-th child with that name / of any name in document order, counted from 1; negative n counts
// from the end. The mq*Child commands take an extra index for a "#name" token: the index-th (from 0) child with
// that name. menuType 1 is the strings root (strings.xml plus Data\Menus\Strings\*.xml), 2 the active tile.
#include "OBSE/MenuQue.h"
#include "OBSE/PluginAPI.h"
#include "OBSE/CommandTable.h"
#include "OBSE/CommandTable_Decls.h"
#include "OBSE/ParamInfos.h"
#include "OBSE/GameAPI.h"
#include "OBSE/GameObjects.h"
#include "OBSE/GameForms.h"
#include "OBSE/GameActorValues.h"
#include "OBSE/GameMenus.h"
#include "OBSE/StringVar.h"
#include "OBSE/ArrayVar.h"
#include "OBSE/FunctionScripts.h"
#include "OBSE/ScriptTokens.h"
#include "OBSE/Utilities.h"
#include "Oblivion/AI/PlayerCharacter.h"
#include "Oblivion/Interface/Font.h"
#include "Oblivion/Interface/Menus/GenericMenu.h"
#include "Oblivion/Interface/Menus/MagicPopupMenu.h"
#include "TESShared/FileIO/BSFile.h"
#include "TESShared/FileIO/FileFinder.h"
#include "TESShared/TESDataHandler.h"
#include "TESShared/TESQuest.h"
#include "TESShared/TESQuestTarget.h"
#include "TESShared/TESSkill.h"
#include <mbstring.h>

namespace
{
    // ---- helpers

    const char* const kEventNames[] = { "OnOpen", "OnClose", "OnClick", "OnMouseover", "OnTextEdit", "OnTextEditDone" };
    enum { kEvt_OnOpen, kEvt_OnClose, kEvt_OnClick, kEvt_OnMouseover, kEvt_OnTextEdit, kEvt_OnTextEditDone, kEvt_Max };

    struct Handler
    {
        UInt32  evt;
        Script* script;
        SInt32  menu;   // 0: any
        SInt32  id;     // -1: any
    };

    struct PendingEvent
    {
        UInt32      evt;
        SInt32      menu;
        std::string str1;   // tile path (OnClick/OnMouseover) or text (OnTextEdit*)
        std::string str2;   // tile path (OnTextEdit*)
        SInt32      id;
    };

    std::vector<Handler>      s_handlers;
    std::vector<PendingEvent> s_pending;
    std::vector<Tile*>        s_lastMenus;
    const char*               s_currentEvent = nullptr;

    SInt32 s_genericButton = -1;
    SInt32 s_closingID = 0;
    Tile*  s_closingTile = nullptr;

    EditableTextField* s_editingField = nullptr;
    std::string        s_lastEditText;

    bool StrIEq(const char* a, const char* b)
    {
        return a && b && !_stricmp(a, b);
    }

    void SplitPath(const char* path, std::vector<std::string>& out)
    {
        out.clear();
        std::string cur;
        for (const char* p = path; p && *p; ++p)
        {
            if (*p == '\\' || *p == '/')
            {
                if (!cur.empty())
                    out.push_back(cur);
                cur.clear();
            }
            else
                cur += *p;
        }
        if (!cur.empty())
            out.push_back(cur);
    }

    // splits on the separator characters, dropping empty tokens ("file||path" is two tokens)
    void SplitSep(const char* str, const char* seps, std::vector<std::string>& out)
    {
        out.clear();
        std::string cur;
        for (const char* p = str; p && *p; ++p)
        {
            if (strchr(seps, *p))
            {
                if (!cur.empty())
                    out.push_back(cur);
                cur.clear();
            }
            else
                cur += *p;
        }
        if (!cur.empty())
            out.push_back(cur);
    }

    // n-th child (from 1, document order; negative from the end) with the name, or of any name for null
    Tile* NthChild(Tile* parent, const char* name, SInt32 n)
    {
        if (!parent)
            return nullptr;
        if (!n)
            n = 1;
        SInt32 k = 0;
        // children are added at the head of the list, so the document order runs from the tail
        auto* node = n > 0 ? parent->xChildren.m_pkTail : parent->xChildren.m_pkHead;
        SInt32 want = n > 0 ? n : -n;
        while (node)
        {
            Tile* c = node->m_element;
            if (c && (!name || StrIEq(c->GetName(), name)) && ++k == want)
                return c;
            node = n > 0 ? node->m_pkPrev : node->m_pkNext;
        }
        return nullptr;
    }

    // position of the tile in its parent's list (from 1); bSameName counts only children with its name
    SInt32 ChildPosition(Tile* tile, bool bReverse, bool bSameName)
    {
        Tile* parent = tile ? tile->GetParent() : nullptr;
        if (!parent)
            return 0;
        SInt32 k = 0;
        auto* node = bReverse ? parent->xChildren.m_pkHead : parent->xChildren.m_pkTail;
        while (node)
        {
            Tile* c = node->m_element;
            if (c && (!bSameName || StrIEq(c->GetName(), tile->GetName())))
            {
                ++k;
                if (c == tile)
                    return k;
            }
            node = bReverse ? node->m_pkNext : node->m_pkPrev;
        }
        return 0;
    }

    UInt32 ChildCount(Tile* tile)
    {
        UInt32 k = 0;
        for (auto* node = tile->xChildren.m_pkHead; node; node = node->m_pkNext)
            if (node->m_element)
                ++k;
        return k;
    }

    Tile* GetRoot(SInt32 menuType)
    {
        if (menuType == 1)
        {
            InterfaceManager* im = InterfaceManager::Instance(false, false);
            return im ? im->GetStringRoot() : nullptr;
        }
        if (menuType == 2)
            return GetActiveTile();
        Menu* menu = GetMenuByType(menuType);
        return menu ? (Tile*)menu->GetMenuTile() : nullptr;
    }

    // walks count tokens from root; childIndex (>= 0) picks among same-named children for a "#name" token
    Tile* ResolveTile(Tile* root, const std::vector<std::string>& toks, size_t count, SInt32 childIndex)
    {
        Tile* t = root;
        for (size_t i = 0; i < count && t; ++i)
        {
            const std::string& tok = toks[i];
            size_t h = tok.find('#');
            if (h == std::string::npos)
            {
                t = Tile_GetChildByName(t, tok.c_str());
                continue;
            }
            std::string name = tok.substr(0, h);
            const char* idx = tok.c_str() + h + 1;
            char* end = nullptr;
            long n = strtol(idx, &end, 10);
            if (end != idx && !*end)
                t = NthChild(t, name.empty() ? nullptr : name.c_str(), (SInt32)n);
            else if (*idx)
                t = NthChild(t, idx, childIndex >= 0 ? childIndex + 1 : 1);
            else
                t = nullptr;
        }
        return t;
    }

    Tile* ResolveComponent(const char* path, SInt32 menuType, SInt32 childIndex = -1)
    {
        Tile* root = GetRoot(menuType);
        if (!root)
            return nullptr;
        std::vector<std::string> toks;
        SplitPath(path, toks);
        return ResolveTile(root, toks, toks.size(), childIndex);
    }

    SInt32 TraitID(const char* name, bool bCreate)
    {
        SInt32 id = Tile::TextToTrait(name);
        if (!id && bCreate && name[0] == '_')
            id = Tile::AddNewTrait(name, -1);
        return id;
    }

    // "component\...\trait": the tile and the trait id
    bool ResolveTrait(Tile* root, const char* path, SInt32 childIndex, bool bCreateTrait, Tile*& outTile, SInt32& outTrait)
    {
        if (!root)
            return false;
        std::vector<std::string> toks;
        SplitPath(path, toks);
        if (toks.empty())
            return false;
        outTile = ResolveTile(root, toks, toks.size() - 1, childIndex);
        if (!outTile)
            return false;
        outTrait = TraitID(toks.back().c_str(), bCreateTrait);
        return outTrait != 0;
    }

    bool ResolveTrait(const char* path, SInt32 menuType, SInt32 childIndex, bool bCreateTrait, Tile*& outTile, SInt32& outTrait)
    {
        return ResolveTrait(GetRoot(menuType), path, childIndex, bCreateTrait, outTile, outTrait);
    }

    float GetFloatTrait(Tile* tile, SInt32 trait)
    {
        Tile::Value* v = tile->GetValue(trait);
        return v ? v->fValue : 0.0f;
    }

    std::string GetStringTrait(Tile* tile, SInt32 trait)
    {
        Tile::Value* v = tile->GetValue(trait);
        if (!v)
            return "";
        if (v->IsString())
            return v->xString.m_data ? v->xString.m_data : "";
        char buf[64];
        sprintf_s(buf, "%g", v->fValue);
        return buf;
    }

    bool SetFloatTrait(Tile* tile, SInt32 trait, float value, bool bCreate)
    {
        if (!bCreate && !tile->GetValue(trait))
            return false;
        tile->Set(trait, value);
        return true;
    }

    bool SetStringTrait(Tile* tile, SInt32 trait, const char* value, bool bCreate)
    {
        if (!bCreate && !tile->GetValue(trait))
            return false;
        tile->Set(trait, value);
        return true;
    }

    // "path|value" -> path, value (the value may itself contain separators)
    bool SplitPathValue(char* buf, const char* seps, char*& path, char*& value)
    {
        char* p = (char*)_mbspbrk((unsigned char*)buf, (const unsigned char*)seps);
        if (!p)
            return false;
        *p = 0;
        path = buf;
        value = p + 1;
        return true;
    }

    bool FileExists(const char* path)
    {
        BSFile* f = FileFinder::GetBSFile(path, NiFile::READ_ONLY, 0x2800, 4);
        bool bGood = f && (bool)*f;
        if (f)
            delete f;
        return bGood;
    }

    // Menu::xTemplates is protected; a member pointer through a derived class reaches it
    struct MenuTemplates : Menu
    {
        static BSSimpleList<Tile::TileTemplate*>* Of(Menu* m) { return &(m->*(&MenuTemplates::xTemplates)); }
    };

    bool MenuHasTemplate(Menu* menu, const char* name)
    {
        for (BSSimpleList<Tile::TileTemplate*>* l = MenuTemplates::Of(menu); l; l = l->m_pkNext)
            if (l->m_item && !l->m_item->xName.CompareI(name))
                return true;
        return false;
    }

    UInt8 ModIndex(Script* script)
    {
        return script ? script->GetModIndex() : 0xFF;
    }

    void ReturnForm(double& result, TESForm* form)
    {
        *(UInt32*)&result = form ? form->GetFormID() : 0;
    }

    // ---- menu event handlers

    class MenuEventCaller : public InternalFunctionCaller
    {
    public:
        MenuEventCaller(Script* script, const PendingEvent& evt) : InternalFunctionCaller(script), m_evt(evt) { }

        virtual bool PopulateArgs(ScriptEventList* eventList, FunctionInfo* info) override
        {
            // OnOpen/OnClose: menu; OnClick/OnMouseover: menu, tile, id; OnTextEdit*: menu, text, tile
            for (UInt32 i = 0; i < 3; i++)
            {
                UserFunctionParam* param = info->GetParam(i);
                if (!param)
                    break;
                SCRIPT_LOCAL* var = eventList->GetVariable(param->varIdx);
                if (!var)
                    return false;
                double num = 0;
                const char* str = "";
                if (i == 0)
                    num = m_evt.menu;
                else if (i == 1)
                    str = m_evt.str1.c_str();
                else if (m_evt.evt >= kEvt_OnTextEdit)
                    str = m_evt.str2.c_str();
                else
                    num = m_evt.id;
                switch (param->varType)
                {
                case Script::eVarType_Integer:
                case Script::eVarType_Float:
                    var->fValue = num;
                    break;
                case Script::eVarType_String:
                    var->fValue = g_StringMap.Add(info->GetScript()->GetModIndex(), str, true);
                    break;
                default:
                    var->fValue = 0;
                    break;
                }
            }
            return true;
        }

    private:
        const PendingEvent& m_evt;
    };

    bool HasHandlers(UInt32 evt)
    {
        for (const Handler& h : s_handlers)
            if (h.evt == evt)
                return true;
        return false;
    }

    void Dispatch(const PendingEvent& e)
    {
        std::vector<Script*> scripts;
        for (const Handler& h : s_handlers)
        {
            if (h.evt != e.evt || (h.menu && h.menu != e.menu))
                continue;
            if (h.id != -1 && (e.evt == kEvt_OnClick || e.evt == kEvt_OnMouseover) && h.id != e.id)
                continue;
            scripts.push_back(h.script);
        }
        for (Script* script : scripts)
        {
            const char* saved = s_currentEvent;
            s_currentEvent = kEventNames[e.evt];
            ScriptToken* res = UserFunctionManager::Call(MenuEventCaller(script, e));
            delete res;
            s_currentEvent = saved;
        }
    }

    void QueueTileEvent(UInt32 evt, Tile* target)
    {
        if (!target || !HasHandlers(evt))
            return;
        Menu* menu = target->GetMenu();
        PendingEvent e;
        e.evt = evt;
        e.menu = menu ? menu->iClass : 0;
        e.str1 = Tile_GetQualifiedName(target);
        Tile::Value* id = target->GetValue(Tile::eID);
        e.id = id ? (SInt32)id->fValue : -1;
        s_pending.push_back(std::move(e));
    }

    SInt32 EventFromName(const char* name)
    {
        for (UInt32 i = 0; i < kEvt_Max; i++)
            if (StrIEq(name, kEventNames[i]))
                return (SInt32)i;
        return -1;
    }

    const char* FontStem(const char* path, char* buf, size_t size)
    {
        const char* name = path;
        for (const char* p = path; *p; ++p)
            if (*p == '\\' || *p == '/')
                name = p + 1;
        strncpy_s(buf, size, name, _TRUNCATE);
        char* dot = strrchr(buf, '.');
        if (dot)
            *dot = 0;
        return buf;
    }
}

// ---- parameter lists (MenuQue's)

static ParamInfo kParams_MQ_OptionalQuest[1] = { { "quest", kParamType_Quest, 1 } };
static ParamInfo kParams_MQ_Quest[1] = { { "quest", kParamType_Quest, 0 } };
static ParamInfo kParams_MQ_Test[7] =
{
    { "int", kParamType_Integer, 1 }, { "float", kParamType_Float, 1 }, { "float", kParamType_Float, 1 },
    { "float", kParamType_Float, 1 }, { "float", kParamType_Float, 1 }, { "float", kParamType_Float, 1 },
    { "float", kParamType_Float, 1 },
};
static ParamInfo kParams_MQ_TwoOptionalInts[2] = { { "int", kParamType_Integer, 1 }, { "int", kParamType_Integer, 1 } };
static ParamInfo kParams_MQ_Fmt[SIZEOF_FMT_STRING_PARAMS] = { FORMAT_STRING_PARAMS };
static ParamInfo kParams_MQ_Fmt_Int[SIZEOF_FMT_STRING_PARAMS + 1] = { FORMAT_STRING_PARAMS, { "int", kParamType_Integer, 0 } };
static ParamInfo kParams_MQ_Fmt_OptInt[SIZEOF_FMT_STRING_PARAMS + 1] = { FORMAT_STRING_PARAMS, { "int", kParamType_Integer, 1 } };
static ParamInfo kParams_MQ_Fmt_Int_Int[SIZEOF_FMT_STRING_PARAMS + 2] =
    { FORMAT_STRING_PARAMS, { "int", kParamType_Integer, 0 }, { "int", kParamType_Integer, 0 } };
static ParamInfo kParams_MQ_Fmt_Int_OptInt[SIZEOF_FMT_STRING_PARAMS + 2] =
    { FORMAT_STRING_PARAMS, { "int", kParamType_Integer, 0 }, { "int", kParamType_Integer, 1 } };
static ParamInfo kParams_MQ_Fmt_Int_Int_OptInt[SIZEOF_FMT_STRING_PARAMS + 3] =
    { FORMAT_STRING_PARAMS, { "int", kParamType_Integer, 0 }, { "int", kParamType_Integer, 0 }, { "int", kParamType_Integer, 1 } };
static ParamInfo kParams_MQ_Fmt_Int_Int_Float_OptInt[SIZEOF_FMT_STRING_PARAMS + 4] =
    { FORMAT_STRING_PARAMS, { "int", kParamType_Integer, 0 }, { "int", kParamType_Integer, 0 }, { "float", kParamType_Float, 0 },
      { "int", kParamType_Integer, 1 } };
static ParamInfo kParams_MQ_Fmt_Int_OptFloat[SIZEOF_FMT_STRING_PARAMS + 2] =
    { FORMAT_STRING_PARAMS, { "int", kParamType_Integer, 0 }, { "float", kParamType_Float, 1 } };
static ParamInfo kParams_MQ_Fmt_Int_Float[SIZEOF_FMT_STRING_PARAMS + 2] =
    { FORMAT_STRING_PARAMS, { "int", kParamType_Integer, 0 }, { "float", kParamType_Float, 0 } };
static ParamInfo kParams_MQ_Fmt_Int_OptInt_OptInt[SIZEOF_FMT_STRING_PARAMS + 3] =
    { FORMAT_STRING_PARAMS, { "int", kParamType_Integer, 0 }, { "int", kParamType_Integer, 1 }, { "int", kParamType_Integer, 1 } };
static ParamInfo kParams_MQ_Fmt_OptInt_OptFloat[SIZEOF_FMT_STRING_PARAMS + 2] =
    { FORMAT_STRING_PARAMS, { "int", kParamType_Integer, 1 }, { "float", kParamType_Float, 1 } };
static ParamInfo kParams_MQ_Fmt_Int_OptFloat_OptInt[SIZEOF_FMT_STRING_PARAMS + 3] =
    { FORMAT_STRING_PARAMS, { "int", kParamType_Integer, 0 }, { "float", kParamType_Float, 1 }, { "int", kParamType_Integer, 1 } };
static ParamInfo kParams_MQ_Fmt_Int_Float_Float_Float[SIZEOF_FMT_STRING_PARAMS + 4] =
    { FORMAT_STRING_PARAMS, { "int", kParamType_Integer, 0 }, { "float", kParamType_Float, 0 }, { "float", kParamType_Float, 0 },
      { "float", kParamType_Float, 0 } };
static ParamInfo kParams_MQ_String_OptInt[2] = { { "string", kParamType_String, 0 }, { "int", kParamType_Integer, 1 } };
static ParamInfo kParams_MQ_Int[1] = { { "int", kParamType_Integer, 0 } };
static ParamInfo kParams_MQ_OptInt[1] = { { "int", kParamType_Integer, 1 } };
static ParamInfo kParams_MQ_Int_Int_OptInt[3] =
    { { "int", kParamType_Integer, 0 }, { "int", kParamType_Integer, 0 }, { "int", kParamType_Integer, 1 } };
static ParamInfo kParams_MQ_EventHandler[5] =
{
    { "event", kParamType_String, 0 }, { "script", kParamType_MagicItem, 0 }, { "menu", kParamType_Integer, 0 },
    { "id", kParamType_Integer, 1 }, { "int", kParamType_Integer, 1 },
};
static ParamInfo kParams_MQ_ThreeOptionalFloats[3] =
    { { "float", kParamType_Float, 1 }, { "float", kParamType_Float, 1 }, { "float", kParamType_Float, 1 } };
static ParamInfo kParams_MQ_OptWorld_OptInt[2] = { { "worldspace", kParamType_WorldSpace, 1 }, { "int", kParamType_Integer, 1 } };
static ParamInfo kParams_MQ_Axis_OptInt[2] = { { "axis", kParamType_Axis, 0 }, { "int", kParamType_Integer, 1 } };
static ParamInfo kParams_MQ_Int_OptWorld[2] = { { "int", kParamType_Integer, 0 }, { "worldspace", kParamType_WorldSpace, 1 } };
static ParamInfo kParams_MQ_OptInt_OptWorld[2] = { { "int", kParamType_Integer, 1 }, { "worldspace", kParamType_WorldSpace, 1 } };
static ParamInfo kParams_MQ_InvObj[1] = { { "skill", kParamType_InventoryObject, 0 } };
static ParamInfo kParams_MQ_InvObj_OptInt_OptFloat[3] =
    { { "skill", kParamType_InventoryObject, 0 }, { "int", kParamType_Integer, 1 }, { "float", kParamType_Float, 1 } };
static ParamInfo kParams_MQ_InvObj_Float[2] = { { "skill", kParamType_InventoryObject, 0 }, { "float", kParamType_Float, 0 } };
static ParamInfo kParams_MQ_InvObj_Int[2] = { { "skill", kParamType_InventoryObject, 0 }, { "int", kParamType_Integer, 0 } };
static ParamInfo kParams_MQ_InvObj_OptInt[2] = { { "skill", kParamType_InventoryObject, 0 }, { "int", kParamType_Integer, 1 } };
static ParamInfo kParams_MQ_Float_InvObj_OptInt[3] =
    { { "float", kParamType_Float, 0 }, { "skill", kParamType_InventoryObject, 0 }, { "int", kParamType_Integer, 1 } };
static ParamInfo kParams_MQ_Int_OptNPC[2] = { { "int", kParamType_Integer, 0 }, { "npc", kParamType_NPC, 1 } };
static ParamInfo kParams_MQ_Int_Int[2] = { { "int", kParamType_Integer, 0 }, { "int", kParamType_Integer, 0 } };

// ---- commands

// returns a neutral value; registered so scripts using it keep running
static bool Cmd_MQ_Stub_Execute(COMMAND_ARGS)
{
    result = 0;
    return true;
}

static bool Cmd_MQ_StubString_Execute(COMMAND_ARGS)
{
    result = 0;
    AssignToStringVar(PASS_COMMAND_ARGS, "");
    return true;
}

static bool Cmd_MQ_StubArray_Execute(COMMAND_ARGS)
{
    result = g_ArrayMap.Create(kDataType_Numeric, true, ModIndex(scriptObj));
    return true;
}

static bool Cmd_mqSetMessageBoxSource_Execute(COMMAND_ARGS)
{
    TESForm* quest = nullptr;
    result = 0;
    if (ExtractArgs(PASS_EXTRACT_ARGS, &quest))
    {
        MessageBox_SetScriptRefID(quest ? quest->GetFormID() : 0);
        result = 1;
    }
    return true;
}

static bool Cmd_mqGetSelectedClass_Execute(COMMAND_ARGS) { return kCommandInfo_GetClassMenuSelectedClass.execute(PASS_COMMAND_ARGS); }
static bool Cmd_mqGetHighlightedClass_Execute(COMMAND_ARGS) { return kCommandInfo_GetClassMenuHighlightedClass.execute(PASS_COMMAND_ARGS); }
static bool Cmd_mqGetEnchMenuBaseItem_Execute(COMMAND_ARGS) { return kCommandInfo_GetEnchMenuBaseItem.execute(PASS_COMMAND_ARGS); }
static bool Cmd_mqGetMapMarkers_Execute(COMMAND_ARGS) { return kCommandInfo_GetMapMarkers.execute(PASS_COMMAND_ARGS); }
static bool Cmd_mqGetCurrentQuests_Execute(COMMAND_ARGS) { return kCommandInfo_GetCurrentQuests.execute(PASS_COMMAND_ARGS); }
static bool Cmd_mqGetCompletedQuests_Execute(COMMAND_ARGS) { return kCommandInfo_GetCompletedQuests.execute(PASS_COMMAND_ARGS); }
static bool Cmd_mqGetActiveQuest_Execute(COMMAND_ARGS) { return kCommandInfo_GetActiveQuest.execute(PASS_COMMAND_ARGS); }
static bool Cmd_mqSetActiveQuest_Execute(COMMAND_ARGS) { return kCommandInfo_SetActiveQuest.execute(PASS_COMMAND_ARGS); }
static bool Cmd_mqGetQuestCompleted_Execute(COMMAND_ARGS) { return kCommandInfo_IsQuestCompleted.execute(PASS_COMMAND_ARGS); }
static bool Cmd_mqUncompleteQuest_Execute(COMMAND_ARGS) { return kCommandInfo_UncompleteQuest.execute(PASS_COMMAND_ARGS); }
static bool Cmd_GetAVSkillMasteryLevelC_MQ_Execute(COMMAND_ARGS) { return kCommandInfo_GetAVSkillMasteryLevelC.execute(PASS_COMMAND_ARGS); }

// mqGet/SetMenuChild*: fmt path, menuType, child index, [int]
static bool Cmd_mqGetMenuChildFloatValue_Execute(COMMAND_ARGS)
{
    char buf[kMaxMessageLength] = { 0 };
    UInt32 menuType = 0, index = 0, unused = 0;
    result = 0;
    if (!ExtractFormatStringArgs(0, buf, paramInfo, arg1, opcodeOffset, scriptObj, eventList, SIZEOF_FMT_STRING_PARAMS + 3, &menuType, &index, &unused))
        return true;
    Tile* tile; SInt32 trait;
    if (ResolveTrait(buf, menuType, index, false, tile, trait))
        result = GetFloatTrait(tile, trait);
    return true;
}

static bool Cmd_mqGetMenuChildStringValue_Execute(COMMAND_ARGS)
{
    char buf[kMaxMessageLength] = { 0 };
    UInt32 menuType = 0, index = 0, unused = 0;
    std::string str;
    if (ExtractFormatStringArgs(0, buf, paramInfo, arg1, opcodeOffset, scriptObj, eventList, SIZEOF_FMT_STRING_PARAMS + 3, &menuType, &index, &unused))
    {
        Tile* tile; SInt32 trait;
        if (ResolveTrait(buf, menuType, index, false, tile, trait))
            str = GetStringTrait(tile, trait);
    }
    AssignToStringVar(PASS_COMMAND_ARGS, str.c_str());
    return true;
}

static bool Cmd_mqSetMenuChildFloatValue_Execute(COMMAND_ARGS)
{
    char buf[kMaxMessageLength] = { 0 };
    UInt32 menuType = 0, index = 0, unused = 0;
    float value = 0;
    result = 0;
    if (!ExtractFormatStringArgs(0, buf, paramInfo, arg1, opcodeOffset, scriptObj, eventList, SIZEOF_FMT_STRING_PARAMS + 4, &menuType, &index, &value, &unused))
        return true;
    Tile* tile; SInt32 trait;
    if (ResolveTrait(buf, menuType, index, true, tile, trait) && SetFloatTrait(tile, trait, value, true))
        result = 1;
    return true;
}

static bool Cmd_mqSetMenuChildStringValue_Execute(COMMAND_ARGS)
{
    char buf[kMaxMessageLength] = { 0 };
    UInt32 menuType = 0, index = 0, unused = 0;
    result = 0;
    if (!ExtractFormatStringArgs(0, buf, paramInfo, arg1, opcodeOffset, scriptObj, eventList, SIZEOF_FMT_STRING_PARAMS + 3, &menuType, &index, &unused))
        return true;
    char *path, *value;
    if (!SplitPathValue(buf, GetSeparatorChars(scriptObj), path, value))
        return true;
    Tile* tile; SInt32 trait;
    if (ResolveTrait(path, menuType, index, true, tile, trait) && SetStringTrait(tile, trait, value, true))
        result = 1;
    return true;
}

static bool Cmd_mqGetMenuChildHasTrait_Execute(COMMAND_ARGS)
{
    char buf[kMaxMessageLength] = { 0 };
    UInt32 menuType = 0, index = 0, unused = 0;
    result = 0;
    if (!ExtractFormatStringArgs(0, buf, paramInfo, arg1, opcodeOffset, scriptObj, eventList, SIZEOF_FMT_STRING_PARAMS + 3, &menuType, &index, &unused))
        return true;
    Tile* tile; SInt32 trait;
    if (ResolveTrait(buf, menuType, index, false, tile, trait) && tile->GetValue(trait))
        result = 1;
    return true;
}

static bool Cmd_mqGetMenuChildName_Execute(COMMAND_ARGS)
{
    char buf[kMaxMessageLength] = { 0 };
    UInt32 menuType = 0, index = 0, bFull = 0;
    std::string str;
    if (ExtractFormatStringArgs(0, buf, paramInfo, arg1, opcodeOffset, scriptObj, eventList, SIZEOF_FMT_STRING_PARAMS + 3, &menuType, &index, &bFull))
    {
        Tile* tile = ResolveComponent(buf, menuType, index);
        if (tile)
            str = bFull ? Tile_GetQualifiedName(tile) : (tile->GetName() ? tile->GetName() : "");
    }
    AssignToStringVar(PASS_COMMAND_ARGS, str.c_str());
    return true;
}

// the number of children; for a trailing "#name", the number of children with that name
static bool Cmd_mqGetMenuChildCount_Execute(COMMAND_ARGS)
{
    char buf[kMaxMessageLength] = { 0 };
    UInt32 menuType = 0;
    result = 0;
    if (!ExtractFormatStringArgs(0, buf, paramInfo, arg1, opcodeOffset, scriptObj, eventList, SIZEOF_FMT_STRING_PARAMS + 1, &menuType))
        return true;
    std::vector<std::string> toks;
    SplitPath(buf, toks);
    Tile* root = GetRoot(menuType);
    if (!root)
        return true;
    if (!toks.empty() && toks.back()[0] == '#' && !isdigit((unsigned char)toks.back()[1]) && toks.back()[1] != '-')
    {
        Tile* parent = ResolveTile(root, toks, toks.size() - 1, -1);
        if (!parent)
            return true;
        const char* name = toks.back().c_str() + 1;
        UInt32 k = 0;
        for (auto* node = parent->xChildren.m_pkHead; node; node = node->m_pkNext)
            if (node->m_element && StrIEq(node->m_element->GetName(), name))
                ++k;
        result = k;
        return true;
    }
    Tile* tile = ResolveTile(root, toks, toks.size(), -1);
    if (tile)
        result = ChildCount(tile);
    return true;
}

static bool Cmd_mqCreateMenuFloatValue_Execute(COMMAND_ARGS)
{
    char buf[kMaxMessageLength] = { 0 };
    UInt32 menuType = 0;
    float value = 0;
    result = 0;
    if (!ExtractFormatStringArgs(0, buf, paramInfo, arg1, opcodeOffset, scriptObj, eventList, SIZEOF_FMT_STRING_PARAMS + 2, &menuType, &value))
        return true;
    Tile* tile; SInt32 trait;
    if (ResolveTrait(buf, menuType, -1, true, tile, trait) && SetFloatTrait(tile, trait, value, true))
        result = 1;
    return true;
}

static bool Cmd_mqCreateMenuStringValue_Execute(COMMAND_ARGS)
{
    char buf[kMaxMessageLength] = { 0 };
    UInt32 menuType = 0;
    result = 0;
    if (!ExtractFormatStringArgs(0, buf, paramInfo, arg1, opcodeOffset, scriptObj, eventList, SIZEOF_FMT_STRING_PARAMS + 1, &menuType))
        return true;
    char *path, *value;
    if (!SplitPathValue(buf, GetSeparatorChars(scriptObj), path, value))
        return true;
    Tile* tile; SInt32 trait;
    if (ResolveTrait(path, menuType, -1, true, tile, trait) && SetStringTrait(tile, trait, value, true))
        result = 1;
    return true;
}

// mq*MenuActive*: paths from the active tile
static bool Cmd_mqGetMenuActiveFloatValue_Execute(COMMAND_ARGS)
{
    char buf[kMaxMessageLength] = { 0 };
    UInt32 menuType = 0;
    result = 0;
    if (!ExtractFormatStringArgs(0, buf, paramInfo, arg1, opcodeOffset, scriptObj, eventList, SIZEOF_FMT_STRING_PARAMS + 1, &menuType))
        return true;
    Tile* tile; SInt32 trait;
    if (ResolveTrait(GetActiveTile(), buf, -1, false, tile, trait))
        result = GetFloatTrait(tile, trait);
    return true;
}

static bool Cmd_mqGetMenuActiveStringValue_Execute(COMMAND_ARGS)
{
    char buf[kMaxMessageLength] = { 0 };
    UInt32 menuType = 0;
    std::string str;
    if (ExtractFormatStringArgs(0, buf, paramInfo, arg1, opcodeOffset, scriptObj, eventList, SIZEOF_FMT_STRING_PARAMS + 1, &menuType))
    {
        Tile* tile; SInt32 trait;
        if (ResolveTrait(GetActiveTile(), buf, -1, false, tile, trait))
            str = GetStringTrait(tile, trait);
    }
    AssignToStringVar(PASS_COMMAND_ARGS, str.c_str());
    return true;
}

static bool Cmd_mqSetMenuActiveFloatValue_Execute(COMMAND_ARGS)
{
    char buf[kMaxMessageLength] = { 0 };
    UInt32 menuType = 0;
    float value = 0;
    result = 0;
    if (!ExtractFormatStringArgs(0, buf, paramInfo, arg1, opcodeOffset, scriptObj, eventList, SIZEOF_FMT_STRING_PARAMS + 2, &menuType, &value))
        return true;
    Tile* tile; SInt32 trait;
    if (ResolveTrait(GetActiveTile(), buf, -1, true, tile, trait) && SetFloatTrait(tile, trait, value, true))
        result = 1;
    return true;
}

static bool Cmd_mqSetMenuActiveStringValue_Execute(COMMAND_ARGS)
{
    char buf[kMaxMessageLength] = { 0 };
    UInt32 menuType = 0;
    result = 0;
    if (!ExtractFormatStringArgs(0, buf, paramInfo, arg1, opcodeOffset, scriptObj, eventList, SIZEOF_FMT_STRING_PARAMS + 1, &menuType))
        return true;
    char *path, *value;
    if (!SplitPathValue(buf, GetSeparatorChars(scriptObj), path, value))
        return true;
    Tile* tile; SInt32 trait;
    if (ResolveTrait(GetActiveTile(), path, -1, true, tile, trait) && SetStringTrait(tile, trait, value, true))
        result = 1;
    return true;
}

static bool Cmd_mqGetMenuActiveChildIndex_Execute(COMMAND_ARGS)
{
    UInt32 bReverse = 0, bSameName = 0;
    result = 0;
    ExtractArgs(PASS_EXTRACT_ARGS, &bReverse, &bSameName);
    Tile* tile = GetActiveTile();
    if (tile)
        result = ChildPosition(tile, bReverse != 0, bSameName != 0);
    return true;
}

// mq*MenuGlobal*: paths from the strings root
static bool Cmd_mqGetMenuGlobalStringValue_Execute(COMMAND_ARGS)
{
    char buf[kMaxMessageLength] = { 0 };
    UInt32 unused = 0;
    std::string str;
    if (ExtractFormatStringArgs(0, buf, paramInfo, arg1, opcodeOffset, scriptObj, eventList, SIZEOF_FMT_STRING_PARAMS + 1, &unused))
    {
        Tile* tile; SInt32 trait;
        if (ResolveTrait(buf, 1, -1, false, tile, trait))
            str = GetStringTrait(tile, trait);
    }
    AssignToStringVar(PASS_COMMAND_ARGS, str.c_str());
    return true;
}

static bool Cmd_mqSetMenuGlobalStringValue_Execute(COMMAND_ARGS)
{
    char buf[kMaxMessageLength] = { 0 };
    UInt32 unused = 0;
    result = 0;
    if (!ExtractFormatStringArgs(0, buf, paramInfo, arg1, opcodeOffset, scriptObj, eventList, SIZEOF_FMT_STRING_PARAMS + 1, &unused))
        return true;
    char *path, *value;
    if (!SplitPathValue(buf, GetSeparatorChars(scriptObj), path, value))
        return true;
    Tile* tile; SInt32 trait;
    if (ResolveTrait(path, 1, -1, true, tile, trait) && SetStringTrait(tile, trait, value, true))
        result = 1;
    return true;
}

static bool Cmd_mqSetMenuGlobalFloatValue_Execute(COMMAND_ARGS)
{
    char buf[kMaxMessageLength] = { 0 };
    UInt32 unused = 0;
    float value = 0;
    result = 0;
    if (!ExtractFormatStringArgs(0, buf, paramInfo, arg1, opcodeOffset, scriptObj, eventList, SIZEOF_FMT_STRING_PARAMS + 2, &unused, &value))
        return true;
    Tile* tile; SInt32 trait;
    if (ResolveTrait(buf, 1, -1, true, tile, trait) && SetFloatTrait(tile, trait, value, true))
        result = 1;
    return true;
}

static bool Cmd_mqGetMenuGlobalFloatValue_Execute(COMMAND_ARGS)
{
    char buf[kMaxMessageLength] = { 0 };
    UInt32 unused = 0;
    result = 0;
    if (!ExtractFormatStringArgs(0, buf, paramInfo, arg1, opcodeOffset, scriptObj, eventList, SIZEOF_FMT_STRING_PARAMS + 1, &unused))
        return true;
    Tile* tile; SInt32 trait;
    if (ResolveTrait(buf, 1, -1, false, tile, trait))
        result = GetFloatTrait(tile, trait);
    return true;
}

// InsertXML "file or <xml>|component", menuType: builds the elements as children of the component
static bool Cmd_InsertXML_Execute(COMMAND_ARGS)
{
    char buf[kMaxMessageLength] = { 0 };
    UInt32 menuType = 0, whichChild = 0, bReverse = 0;
    result = 0;
    if (!ExtractFormatStringArgs(0, buf, paramInfo, arg1, opcodeOffset, scriptObj, eventList, SIZEOF_FMT_STRING_PARAMS + 3, &menuType, &whichChild, &bReverse))
        return true;

    // the XML text may contain the separator, so take the component from after the last one
    const char* seps = GetSeparatorChars(scriptObj);
    std::string source = buf, component;
    bool bText = false;
    {
        const char* s = buf;
        while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')
            ++s;
        bText = *s == '<';
    }
    size_t cut = source.find_last_of(seps);
    if (cut != std::string::npos && (!bText || source.find('>', cut) == std::string::npos))
    {
        component = source.substr(cut + 1);
        source.resize(cut);
        while (!source.empty() && strchr(seps, source.back()))
            source.pop_back();
    }
    if (source.empty())
        return true;

    Tile* target = ResolveComponent(component.c_str(), menuType);
    if (!target)
        return true;

    Tile* first = nullptr;
    if (bText)
        first = target->ReadXMLText("MenuQue InsertXML", source.c_str());
    else
    {
        std::string path = "Data\\Menus\\Prefabs\\" + source;
        if (!FileExists(path.c_str()))
        {
            _MESSAGE("MenuQue: InsertXML: file %s not found", path.c_str());
            return true;
        }
        first = target->ReadFile(path.c_str());
    }
    result = first ? 1 : 0;
    return true;
}

// InsertXMLTemplate "template|component|newName" (or "component|template|newName"), menuType
static bool Cmd_InsertXMLTemplate_Execute(COMMAND_ARGS)
{
    char buf[kMaxMessageLength] = { 0 };
    UInt32 menuType = 0, whichChild = 0, bReverse = 0;
    result = 0;
    if (!ExtractFormatStringArgs(0, buf, paramInfo, arg1, opcodeOffset, scriptObj, eventList, SIZEOF_FMT_STRING_PARAMS + 3, &menuType, &whichChild, &bReverse))
        return true;
    std::vector<std::string> toks;
    SplitSep(buf, GetSeparatorChars(scriptObj), toks);
    if (toks.empty())
        return true;
    Menu* menu = GetMenuByType(menuType);
    if (menuType == 2)
    {
        Tile* active = GetActiveTile();
        menu = active ? active->GetMenu() : nullptr;
    }
    if (!menu)
        return true;

    std::string templ, component, newName;
    if (MenuHasTemplate(menu, toks[0].c_str()))
    {
        templ = toks[0];
        if (toks.size() > 1) component = toks[1];
    }
    else if (toks.size() > 1 && MenuHasTemplate(menu, toks[1].c_str()))
    {
        component = toks[0];
        templ = toks[1];
    }
    else
    {
        _MESSAGE("MenuQue: InsertXMLTemplate: no template in %s (menu %d)", buf, menuType);
        return true;
    }
    if (toks.size() > 2)
        newName = toks[2];

    Tile* parent = ResolveComponent(component.c_str(), menuType);
    if (!parent)
        return true;
    Tile* tile = menu->RenderTemplate(parent, templ.c_str(), nullptr);
    if (tile)
    {
        if (!newName.empty())
            tile->SetName(newName.c_str());
        result = 1;
    }
    return true;
}

// mqGetActiveQuestTargets: [{"target": ref, "door": ref}, ...]
static bool Cmd_mqGetActiveQuestTargets_Execute(COMMAND_ARGS)
{
    UInt8 modIndex = ModIndex(scriptObj);
    ArrayID arr = g_ArrayMap.Create(kDataType_Numeric, true, modIndex);
    result = arr;
    if (!pPlayer)
        return true;
    BSSimpleList<TESQuestTarget*>* targets = pPlayer->GetCurrentTargetList();
    double idx = 0;
    for (BSSimpleList<TESQuestTarget*>* l = targets; l && l->m_item; l = l->m_pkNext)
    {
        TESQuestTarget* qt = l->m_item;
        ArrayID entry = g_ArrayMap.Create(kDataType_String, false, modIndex);
        TESObjectREFR* target = qt->GetReference(true);
        TESObjectREFR* door = qt->GetClosestLoadDoor();
        g_ArrayMap.SetElementFormID(entry, ArrayKey("target"), target ? target->GetFormID() : 0);
        g_ArrayMap.SetElementFormID(entry, ArrayKey("door"), door ? door->GetFormID() : 0);
        g_ArrayMap.SetElementArray(arr, ArrayKey(idx), entry);
        idx += 1;
    }
    return true;
}

// ShowGenericMenu "file" [closingID]: Data\Menus\Generic\file
static bool Cmd_ShowGenericMenu_Execute(COMMAND_ARGS)
{
    char file[kMaxMessageLength] = { 0 };
    UInt32 closingID = 0;
    result = 0;
    if (!ExtractArgsEx(paramInfo, arg1, opcodeOffset, scriptObj, eventList, file, &closingID) || !file[0])
        return true;
    std::string path = std::string("Data\\Menus\\Generic\\") + file;
    if (!FileExists(path.c_str()))
    {
        _MESSAGE("MenuQue: ShowGenericMenu: file %s not found", path.c_str());
        return true;
    }
    s_genericButton = -1;
    // MenuQue replaces an open generic menu at once: LINK and Progress Tracker call ShowGenericMenu from a generic
    // menu's OnClick and fill the new menu with SetMenu*Value ... 1011 on the next line. With eDONE the game queues the
    // new menu until the shown one closes; eVALUE with no values skips that check and deletes the old menu tile.
    // Safe here: menu events run from OBSEHooks::OnFrame, never inside the old menu's DoClick.
    if (GenericMenu::Create(file, nullptr, false, nullptr, Interface::eVALUE, (Tile::Value*)nullptr))
    {
        s_closingID = (SInt32)closingID;
        s_closingTile = (SInt32)closingID > 0 ? Menu::GetMenuByClass(Interface::eGenericMenu) : nullptr;
        result = 1;
    }
    return true;
}

// ShowMagicPopupMenu bShow: re-enters the moused-over tile so its menu shows the popup for it again
static bool Cmd_ShowMagicPopupMenu_Execute(COMMAND_ARGS)
{
    UInt32 bShow = 0;
    result = 0;
    if (!ExtractArgs(PASS_EXTRACT_ARGS, &bShow))
        return true;
    if (!bShow)
    {
        MagicPopupMenu::Hide();
        return true;
    }
    InterfaceManager* im = InterfaceManager::Instance(false, false);
    Tile* tile = im ? im->GetMouseOverTarget() : nullptr;
    Menu* menu = tile ? tile->GetMenu() : nullptr;
    if (menu && tile->GetValue(Tile::eID))
        menu->DoEnter((SInt32)tile->GetFloat(Tile::eID), tile);
    return true;
}

static bool Cmd_GetGenericButtonPressed_Execute(COMMAND_ARGS)
{
    result = s_genericButton;
    s_genericButton = -1;
    return true;
}

// Set/RemoveMenuEventHandler "event" script menu [id]
static bool Cmd_SetMenuEventHandler_Execute(COMMAND_ARGS)
{
    char name[0x200] = { 0 };
    TESForm* form = nullptr;
    UInt32 menu = 0, id = (UInt32)-1, unused = 0;
    result = 0;
    if (!ExtractArgsEx(paramInfo, arg1, opcodeOffset, scriptObj, eventList, name, &form, &menu, &id, &unused))
        return true;
    SInt32 evt = EventFromName(name);
    Script* script = OBLIVION_CAST(form, TESForm, Script);
    if (evt < 0 || !script)
        return true;
    for (const Handler& h : s_handlers)
        if (h.evt == (UInt32)evt && h.script == script && h.menu == (SInt32)menu && h.id == (SInt32)id)
        {
            result = 1;
            return true;
        }
    s_handlers.push_back({ (UInt32)evt, script, (SInt32)menu, (SInt32)id });
    result = 1;
    return true;
}

static bool Cmd_RemoveMenuEventHandler_Execute(COMMAND_ARGS)
{
    char name[0x200] = { 0 };
    TESForm* form = nullptr;
    UInt32 menu = 0, id = (UInt32)-1, unused = 0;
    result = 0;
    if (!ExtractArgsEx(paramInfo, arg1, opcodeOffset, scriptObj, eventList, name, &form, &menu, &id, &unused))
        return true;
    SInt32 evt = EventFromName(name);
    Script* script = OBLIVION_CAST(form, TESForm, Script);
    if (evt < 0 || !script)
        return true;
    size_t before = s_handlers.size();
    s_handlers.erase(std::remove_if(s_handlers.begin(), s_handlers.end(), [&](const Handler& h) {
        return h.evt == (UInt32)evt && h.script == script && h.menu == (SInt32)menu && ((SInt32)id == -1 || h.id == (SInt32)id);
    }), s_handlers.end());
    result = s_handlers.size() != before ? 1 : 0;
    return true;
}

static bool Cmd_GetMenuEventType_Execute(COMMAND_ARGS)
{
    AssignToStringVar(PASS_COMMAND_ARGS, s_currentEvent ? s_currentEvent : "");
    return true;
}

// GetFontLoaded "name": 1-5 for a loaded font whose file stem matches, else 0
static bool Cmd_GetFontLoaded_Execute(COMMAND_ARGS)
{
    char buf[kMaxMessageLength] = { 0 };
    result = 0;
    if (!ExtractFormatStringArgs(0, buf, paramInfo, arg1, opcodeOffset, scriptObj, eventList, SIZEOF_FMT_STRING_PARAMS))
        return true;
    FontManager* fm = FontManager::Instance();
    if (!fm)
        return true;
    char want[MAX_PATH], have[MAX_PATH];
    FontStem(buf, want, sizeof(want));
    for (SInt32 i = 0; i < 5; i++)
    {
        Font* font = fm->GetFont(i);
        if (font && font->GetFilename() && !_stricmp(FontStem(font->GetFilename(), have, sizeof(have)), want))
        {
            result = i + 1;
            break;
        }
    }
    return true;
}

static bool Cmd_GetLoadedFonts_Execute(COMMAND_ARGS)
{
    UInt32 unused = 0;
    ExtractArgs(PASS_EXTRACT_ARGS, &unused);
    ArrayID arr = g_ArrayMap.Create(kDataType_Numeric, true, ModIndex(scriptObj));
    result = arr;
    FontManager* fm = FontManager::Instance();
    if (!fm)
        return true;
    char have[MAX_PATH];
    double idx = 0;
    for (SInt32 i = 0; i < 5; i++)
    {
        Font* font = fm->GetFont(i);
        if (font && font->GetFilename())
        {
            g_ArrayMap.SetElementString(arr, ArrayKey(idx), FontStem(font->GetFilename(), have, sizeof(have)));
            idx += 1;
        }
    }
    return true;
}

static bool Cmd_IsTextEditInUse_Execute(COMMAND_ARGS)
{
    UInt32 menuType = 0;
    result = 0;
    ExtractArgs(PASS_EXTRACT_ARGS, &menuType);
    if (s_editingField && (!menuType || GetMenuByType(menuType)))
        result = 1;
    return true;
}

static bool Cmd_GetTextEditString_Execute(COMMAND_ARGS)
{
    std::string str = s_lastEditText;
    if (s_editingField && s_editingField->GetEnteredText())
        str = s_editingField->GetEnteredText();
    AssignToStringVar(PASS_COMMAND_ARGS, str.c_str());
    return true;
}

// GetMousePos X|Y [mode]: 0 fraction of the screen (default), 1 pixels, 2 UI units (height 960); from the top left
static bool Cmd_GetMousePos_Execute(COMMAND_ARGS)
{
    char axis = 0;
    UInt32 mode = 0;
    result = 0;
    if (!ExtractArgs(PASS_EXTRACT_ARGS, &axis, &mode))
        return true;
    InterfaceManager* im = InterfaceManager::Instance(false, false);
    if (!im)
        return true;
    bool bY = axis == 'Y' || axis == 'y';
    float ui = bY ? (float)im->GetCursorY() : (float)im->GetCursorX();
    float uiSize = bY ? InterfaceManager::GetScreenHeight() : InterfaceManager::GetScreenWidth();
    if (uiSize <= 0)
        return true;
    float frac = ui / uiSize;
    if (mode == 1)
        result = frac * (bY ? InterfaceManager::GetRealScreenHeight() : InterfaceManager::GetRealScreenWidth());
    else if (mode == 2)
        result = ui * 960.0f / InterfaceManager::GetScreenHeight();
    else
        result = frac;
    return true;
}

// tile_*: fmt path, menuType
static bool Cmd_tile_GetFloat_Execute(COMMAND_ARGS)
{
    char buf[kMaxMessageLength] = { 0 };
    UInt32 menuType = 0;
    result = 0;
    if (!ExtractFormatStringArgs(0, buf, paramInfo, arg1, opcodeOffset, scriptObj, eventList, SIZEOF_FMT_STRING_PARAMS + 1, &menuType))
        return true;
    Tile* tile; SInt32 trait;
    if (ResolveTrait(buf, menuType, -1, false, tile, trait))
        result = GetFloatTrait(tile, trait);
    return true;
}

static bool Cmd_tile_GetString_Execute(COMMAND_ARGS)
{
    char buf[kMaxMessageLength] = { 0 };
    UInt32 menuType = 0;
    std::string str;
    if (ExtractFormatStringArgs(0, buf, paramInfo, arg1, opcodeOffset, scriptObj, eventList, SIZEOF_FMT_STRING_PARAMS + 1, &menuType))
    {
        Tile* tile; SInt32 trait;
        if (ResolveTrait(buf, menuType, -1, false, tile, trait))
            str = GetStringTrait(tile, trait);
    }
    AssignToStringVar(PASS_COMMAND_ARGS, str.c_str());
    return true;
}

static bool Cmd_tile_HasTrait_Execute(COMMAND_ARGS)
{
    char buf[kMaxMessageLength] = { 0 };
    UInt32 menuType = 0;
    result = 0;
    if (!ExtractFormatStringArgs(0, buf, paramInfo, arg1, opcodeOffset, scriptObj, eventList, SIZEOF_FMT_STRING_PARAMS + 1, &menuType))
        return true;
    Tile* tile; SInt32 trait;
    if (ResolveTrait(buf, menuType, -1, false, tile, trait) && tile->GetValue(trait))
        result = 1;
    return true;
}

static bool Cmd_tile_SetFloat_Execute(COMMAND_ARGS)
{
    char buf[kMaxMessageLength] = { 0 };
    UInt32 menuType = 0, bCreate = 0;
    float value = 0;
    result = 0;
    if (!ExtractFormatStringArgs(0, buf, paramInfo, arg1, opcodeOffset, scriptObj, eventList, SIZEOF_FMT_STRING_PARAMS + 3, &menuType, &value, &bCreate))
        return true;
    Tile* tile; SInt32 trait;
    if (ResolveTrait(buf, menuType, -1, bCreate != 0, tile, trait) && SetFloatTrait(tile, trait, value, bCreate != 0))
        result = 1;
    return true;
}

static bool Cmd_tile_SetString_Execute(COMMAND_ARGS)
{
    char buf[kMaxMessageLength] = { 0 };
    UInt32 menuType = 0, bCreate = 0;
    result = 0;
    if (!ExtractFormatStringArgs(0, buf, paramInfo, arg1, opcodeOffset, scriptObj, eventList, SIZEOF_FMT_STRING_PARAMS + 2, &menuType, &bCreate))
        return true;
    char *path, *value;
    if (!SplitPathValue(buf, GetSeparatorChars(scriptObj), path, value))
        return true;
    Tile* tile; SInt32 trait;
    if (ResolveTrait(path, menuType, -1, bCreate != 0, tile, trait) && SetStringTrait(tile, trait, value, bCreate != 0))
        result = 1;
    return true;
}

// tile_FadeFloat path menuType start end seconds
static bool Cmd_tile_FadeFloat_Execute(COMMAND_ARGS)
{
    char buf[kMaxMessageLength] = { 0 };
    UInt32 menuType = 0;
    float start = 0, end = 0, time = 0;
    result = 0;
    if (!ExtractFormatStringArgs(0, buf, paramInfo, arg1, opcodeOffset, scriptObj, eventList, SIZEOF_FMT_STRING_PARAMS + 4, &menuType, &start, &end, &time))
        return true;
    Tile* tile; SInt32 trait;
    if (!ResolveTrait(buf, menuType, -1, true, tile, trait))
        return true;
    tile->Set(trait, start);
    if (time > 0)
        tile->AddFadeControl(trait, start, end, time);
    else
        tile->Set(trait, end);
    result = 1;
    return true;
}

// tile_GetInfo component menuType which: 0 child count, +-1 index in the parent, +-2 index among same-named
static bool Cmd_tile_GetInfo_Execute(COMMAND_ARGS)
{
    char buf[kMaxMessageLength] = { 0 };
    UInt32 menuType = 0;
    SInt32 which = 0;
    result = 0;
    if (!ExtractFormatStringArgs(0, buf, paramInfo, arg1, opcodeOffset, scriptObj, eventList, SIZEOF_FMT_STRING_PARAMS + 2, &menuType, &which))
        return true;
    Tile* tile = ResolveComponent(buf, menuType);
    if (!tile)
        return true;
    switch (which)
    {
    case 0:  result = ChildCount(tile); break;
    case 1:  result = ChildPosition(tile, false, false); break;
    case -1: result = ChildPosition(tile, true, false); break;
    case 2:  result = ChildPosition(tile, false, true); break;
    case -2: result = ChildPosition(tile, true, true); break;
    }
    return true;
}

static bool Cmd_tile_GetName_Execute(COMMAND_ARGS)
{
    char buf[kMaxMessageLength] = { 0 };
    UInt32 menuType = 0, bFull = 0;
    std::string str;
    if (ExtractFormatStringArgs(0, buf, paramInfo, arg1, opcodeOffset, scriptObj, eventList, SIZEOF_FMT_STRING_PARAMS + 2, &menuType, &bFull))
    {
        Tile* tile = ResolveComponent(buf, menuType);
        if (tile)
            str = bFull ? Tile_GetQualifiedName(tile) : (tile->GetName() ? tile->GetName() : "");
    }
    AssignToStringVar(PASS_COMMAND_ARGS, str.c_str());
    return true;
}

// GetAllSkills: the skill actor value codes
static bool Cmd_GetAllSkills_Execute(COMMAND_ARGS)
{
    ArrayID arr = g_ArrayMap.Create(kDataType_Numeric, true, ModIndex(scriptObj));
    result = arr;
    double idx = 0;
    for (UInt32 av = kActorVal_Armorer; IsSkill(av); av++, idx += 1)
        g_ArrayMap.SetElementNumber(arr, ArrayKey(idx), av);
    return true;
}

static bool Cmd_GetSkillForm_Execute(COMMAND_ARGS)
{
    UInt32 code = 0;
    result = 0;
    if (ExtractArgs(PASS_EXTRACT_ARGS, &code) && IsSkill(code))
        ReturnForm(result, pDataHandler->GetSkill(code - kActorVal_Armorer));
    return true;
}

// ---- command table

#define MQ_CMD(name, help, ref, params, exec) \
    static CommandInfo kMQ_##name = { #name, "", 0, help, ref, (UInt16)(sizeof(params) / sizeof(ParamInfo)), params, exec, nullptr, nullptr, 0 }
#define MQ_CMD0(name, help, ref, exec) \
    static CommandInfo kMQ_##name = { #name, "", 0, help, ref, 0, nullptr, exec, nullptr, nullptr, 0 }
#define MQ_CMD_ALT(name, alt, help, ref, params, exec) \
    static CommandInfo kMQ_##name = { #name, alt, 0, help, ref, (UInt16)(sizeof(params) / sizeof(ParamInfo)), params, exec, nullptr, nullptr, 0 }

// 0x25D0
MQ_CMD(mqSetMessageBoxSource, "sets the source of the next message box", 0, kParams_MQ_OptionalQuest, Cmd_mqSetMessageBoxSource_Execute);
MQ_CMD0(mqGetSelectedClass, "class selected in the class menu", 0, Cmd_mqGetSelectedClass_Execute);
MQ_CMD0(mqGetHighlightedClass, "class highlighted in the class menu", 0, Cmd_mqGetHighlightedClass_Execute);
MQ_CMD(Kyoma_Test, "", 0, kParams_MQ_Test, Cmd_MQ_Stub_Execute);
MQ_CMD0(mqGetEnchMenuBaseItem, "base item of the enchantment menu", 0, Cmd_mqGetEnchMenuBaseItem_Execute);
MQ_CMD(mqGetMapMarkers, "map markers", 0, kParams_MQ_TwoOptionalInts, Cmd_mqGetMapMarkers_Execute);
MQ_CMD(mqGetMenuChildFloatValue, "", 0, kParams_MQ_Fmt_Int_Int_OptInt, Cmd_mqGetMenuChildFloatValue_Execute);
MQ_CMD(mqGetMenuChildStringValue, "", 0, kParams_MQ_Fmt_Int_Int_OptInt, Cmd_mqGetMenuChildStringValue_Execute);
MQ_CMD(mqSetMenuChildFloatValue, "", 0, kParams_MQ_Fmt_Int_Int_Float_OptInt, Cmd_mqSetMenuChildFloatValue_Execute);
MQ_CMD(mqSetMenuChildStringValue, "", 0, kParams_MQ_Fmt_Int_Int_OptInt, Cmd_mqSetMenuChildStringValue_Execute);
MQ_CMD(mqGetMenuChildHasTrait, "", 0, kParams_MQ_Fmt_Int_Int_OptInt, Cmd_mqGetMenuChildHasTrait_Execute);
MQ_CMD(mqGetMenuChildName, "", 0, kParams_MQ_Fmt_Int_Int_OptInt, Cmd_mqGetMenuChildName_Execute);
MQ_CMD(mqGetMenuChildCount, "", 0, kParams_MQ_Fmt_Int, Cmd_mqGetMenuChildCount_Execute);
MQ_CMD(mqCreateMenuFloatValue, "", 0, kParams_MQ_Fmt_Int_OptFloat, Cmd_mqCreateMenuFloatValue_Execute);
MQ_CMD(mqCreateMenuStringValue, "", 0, kParams_MQ_Fmt_Int, Cmd_mqCreateMenuStringValue_Execute);
MQ_CMD(mqGetMenuActiveFloatValue, "", 0, kParams_MQ_Fmt_Int, Cmd_mqGetMenuActiveFloatValue_Execute);
MQ_CMD(mqGetMenuActiveStringValue, "", 0, kParams_MQ_Fmt_Int, Cmd_mqGetMenuActiveStringValue_Execute);
MQ_CMD(mqSetMenuActiveFloatValue, "", 0, kParams_MQ_Fmt_Int_Float, Cmd_mqSetMenuActiveFloatValue_Execute);
MQ_CMD(mqSetMenuActiveStringValue, "", 0, kParams_MQ_Fmt_Int, Cmd_mqSetMenuActiveStringValue_Execute);
MQ_CMD(mqGetMenuActiveChildIndex, "", 0, kParams_MQ_TwoOptionalInts, Cmd_mqGetMenuActiveChildIndex_Execute);
MQ_CMD_ALT(InsertXML, "mqInsertXML", "inserts an XML file or text into a menu component", 0, kParams_MQ_Fmt_Int_OptInt_OptInt, Cmd_InsertXML_Execute);
MQ_CMD(mqGetCurrentQuests, "", 0, kParams_MQ_OptInt, Cmd_mqGetCurrentQuests_Execute);
MQ_CMD0(mqGetCompletedQuests, "", 0, Cmd_mqGetCompletedQuests_Execute);
MQ_CMD0(mqGetActiveQuest, "", 0, Cmd_mqGetActiveQuest_Execute);
MQ_CMD(mqSetActiveQuest, "", 0, kParams_MQ_Quest, Cmd_mqSetActiveQuest_Execute);
MQ_CMD(mqGetQuestCompleted, "", 0, kParams_MQ_Quest, Cmd_mqGetQuestCompleted_Execute);
MQ_CMD(mqUncompleteQuest, "", 0, kParams_MQ_Quest, Cmd_mqUncompleteQuest_Execute);
MQ_CMD0(mqGetActiveQuestTargets, "", 0, Cmd_mqGetActiveQuestTargets_Execute);
MQ_CMD_ALT(InsertXMLTemplate, "mqInsertXMLTemplate", "inserts a menu template into a component", 0, kParams_MQ_Fmt_Int_OptInt_OptInt, Cmd_InsertXMLTemplate_Execute);
MQ_CMD(mqGetMenuGlobalStringValue, "", 0, kParams_MQ_Fmt_OptInt, Cmd_mqGetMenuGlobalStringValue_Execute);
MQ_CMD(mqSetMenuGlobalStringValue, "", 0, kParams_MQ_Fmt_OptInt, Cmd_mqSetMenuGlobalStringValue_Execute);
// 0x26B0
MQ_CMD(mqSetMenuGlobalFloatValue, "", 0, kParams_MQ_Fmt_OptInt_OptFloat, Cmd_mqSetMenuGlobalFloatValue_Execute);
MQ_CMD(mqGetMenuGlobalFloatValue, "", 0, kParams_MQ_Fmt_OptInt, Cmd_mqGetMenuGlobalFloatValue_Execute);
MQ_CMD(ShowGenericMenu, "opens a menu from Data\\Menus\\Generic", 0, kParams_MQ_String_OptInt, Cmd_ShowGenericMenu_Execute);
MQ_CMD(ShowMagicPopupMenu, "shows or hides the magic popup", 0, kParams_MQ_Int, Cmd_ShowMagicPopupMenu_Execute);
MQ_CMD(ShowTrainingMenu, "", 1, kParams_MQ_Int_Int_OptInt, Cmd_MQ_Stub_Execute);
MQ_CMD0(GetGenericButtonPressed, "the last clicked id of a generic menu, once", 0, Cmd_GetGenericButtonPressed_Execute);
MQ_CMD(SetMenuEventHandler, "registers a menu event handler", 0, kParams_MQ_EventHandler, Cmd_SetMenuEventHandler_Execute);
MQ_CMD(RemoveMenuEventHandler, "removes a menu event handler", 0, kParams_MQ_EventHandler, Cmd_RemoveMenuEventHandler_Execute);
MQ_CMD0(GetMenuEventType, "the menu event being handled", 0, Cmd_GetMenuEventType_Execute);
MQ_CMD(GetFontLoaded, "id of a loaded font", 0, kParams_MQ_Fmt, Cmd_GetFontLoaded_Execute);
MQ_CMD(UpdateLocalMap, "", 0, kParams_MQ_Fmt_Int_OptInt, Cmd_MQ_Stub_Execute);
MQ_CMD(GetLocalMapSeen, "", 0, kParams_MQ_ThreeOptionalFloats, Cmd_MQ_Stub_Execute);
MQ_CMD(GetWorldMapData, "", 0, kParams_MQ_OptWorld_OptInt, Cmd_MQ_StubArray_Execute);
MQ_CMD(IsTextEditInUse, "whether a text box is being typed in", 0, kParams_MQ_Int, Cmd_IsTextEditInUse_Execute);
MQ_CMD(GetMousePos, "cursor position", 0, kParams_MQ_Axis_OptInt, Cmd_GetMousePos_Execute);
MQ_CMD(SetWorldMapData, "", 0, kParams_MQ_Int_OptWorld, Cmd_MQ_Stub_Execute);
MQ_CMD(GetWorldMapDoor, "", 0, kParams_MQ_OptInt_OptWorld, Cmd_MQ_Stub_Execute);
MQ_CMD0(GetTextEditString, "", 0, Cmd_GetTextEditString_Execute);
MQ_CMD(ShowTextEditMenu, "", 0, kParams_MQ_Fmt, Cmd_MQ_Stub_Execute);
MQ_CMD(SetTextEditString, "", 0, kParams_MQ_Fmt_OptInt, Cmd_MQ_Stub_Execute);
MQ_CMD(tile_GetFloat, "", 0, kParams_MQ_Fmt_Int, Cmd_tile_GetFloat_Execute);
MQ_CMD(tile_GetString, "", 0, kParams_MQ_Fmt_Int, Cmd_tile_GetString_Execute);
MQ_CMD(tile_HasTrait, "", 0, kParams_MQ_Fmt_Int, Cmd_tile_HasTrait_Execute);
MQ_CMD(GetLoadedFonts, "", 0, kParams_MQ_OptInt, Cmd_GetLoadedFonts_Execute);
MQ_CMD(tile_SetFloat, "", 0, kParams_MQ_Fmt_Int_OptFloat_OptInt, Cmd_tile_SetFloat_Execute);
MQ_CMD(tile_SetString, "", 0, kParams_MQ_Fmt_Int_OptInt, Cmd_tile_SetString_Execute);
MQ_CMD(tile_FadeFloat, "", 0, kParams_MQ_Fmt_Int_Float_Float_Float, Cmd_tile_FadeFloat_Execute);
MQ_CMD(tile_GetInfo, "", 0, kParams_MQ_Fmt_Int_Int, Cmd_tile_GetInfo_Execute);
MQ_CMD(tile_GetName, "", 0, kParams_MQ_Fmt_Int_Int, Cmd_tile_GetName_Execute);
MQ_CMD0(GetTextEditBox, "", 0, Cmd_MQ_StubString_Execute);
MQ_CMD0(GetMouseImage, "", 0, Cmd_MQ_StubString_Execute);
MQ_CMD(SetMouseImage, "", 0, kParams_MQ_Fmt, Cmd_MQ_Stub_Execute);
// 0x27B0
MQ_CMD(GetSkillCode, "", 0, kParams_MQ_InvObj, Cmd_MQ_Stub_Execute);
MQ_CMD(IncrementPlayerSkillUseF, "", 0, kParams_MQ_InvObj_OptInt_OptFloat, Cmd_MQ_Stub_Execute);
MQ_CMD(TriggerPlayerSkillUseF, "", 0, kParams_MQ_InvObj_OptInt_OptFloat, Cmd_MQ_Stub_Execute);
MQ_CMD(ModPlayerSkillExpF, "", 0, kParams_MQ_InvObj_Float, Cmd_MQ_Stub_Execute);
MQ_CMD(GetPlayerSkillUseF, "", 0, kParams_MQ_InvObj, Cmd_MQ_Stub_Execute);
MQ_CMD(GetPlayerSkillAdvancesF, "", 0, kParams_MQ_InvObj, Cmd_MQ_Stub_Execute);
MQ_CMD(SetPlayerSkillAdvancesF, "", 0, kParams_MQ_InvObj_Int, Cmd_MQ_Stub_Execute);
MQ_CMD(GetRequiredSkillExpF, "", 0, kParams_MQ_InvObj, Cmd_MQ_Stub_Execute);
MQ_CMD(GetSkillUseIncrementF, "", 0, kParams_MQ_InvObj_OptInt, Cmd_MQ_Stub_Execute);
MQ_CMD(SetSkillUseIncrementF, "", 0, kParams_MQ_Float_InvObj_OptInt, Cmd_MQ_Stub_Execute);
MQ_CMD(GetSkillGoverningAttributeF, "", 0, kParams_MQ_InvObj, Cmd_MQ_Stub_Execute);
MQ_CMD(SetSkillGoverningAttributeF, "", 0, kParams_MQ_InvObj_Int, Cmd_MQ_Stub_Execute);
MQ_CMD(GetSkillSpecializationF, "", 0, kParams_MQ_InvObj, Cmd_MQ_Stub_Execute);
MQ_CMD(SetSkillSpecializationF, "", 0, kParams_MQ_InvObj_Int, Cmd_MQ_Stub_Execute);
MQ_CMD0(GetAllSkills, "skill codes", 0, Cmd_GetAllSkills_Execute);
MQ_CMD0(ShowLevelUpMenu, "", 0, Cmd_MQ_Stub_Execute);
MQ_CMD(SetTrainerSkillC, "", 0, kParams_MQ_Int_OptNPC, Cmd_MQ_Stub_Execute);
MQ_CMD(GetRequiredSkillExpC, "", 0, kParams_MQ_Int, Cmd_MQ_Stub_Execute);
MQ_CMD(GetSkillSpecializationC, "", 0, kParams_MQ_Int, Cmd_MQ_Stub_Execute);
MQ_CMD(SetSkillSpecializationC, "", 0, kParams_MQ_Int_Int, Cmd_MQ_Stub_Execute);
MQ_CMD0(GetTrainingMenuSkill, "", 0, Cmd_MQ_Stub_Execute);
MQ_CMD0(GetTrainingMenuLevel, "", 0, Cmd_MQ_Stub_Execute);
MQ_CMD0(GetTrainingMenuCost, "", 0, Cmd_MQ_Stub_Execute);
MQ_CMD(GetSkillForm, "skill form of a skill code", 0, kParams_MQ_Int, Cmd_GetSkillForm_Execute);
MQ_CMD(GetAVSkillMasteryLevelC, "mastery level of a skill code", 1, kParams_MQ_Int, Cmd_GetAVSkillMasteryLevelC_MQ_Execute);
MQ_CMD(GetAVSkillMasteryLevelF, "", 1, kParams_MQ_InvObj, Cmd_MQ_Stub_Execute);
MQ_CMD(tile_GetVar, "", 0, kParams_MQ_Fmt_Int, Cmd_tile_GetFloat_Execute);

static bool MenuQue_Query(const OBSEInterface* obse, PluginInfo* info)
{
    info->infoVersion = PluginInfo::kInfoVersion;
    info->name = "OBSE_Kyoma_MenuQue";
    info->version = 16;
    return true;
}

static bool MenuQue_Load(const OBSEInterface* obse)
{
    auto reg = [obse](CommandInfo& info, CommandReturnType type = kRetnType_Default) { obse->RegisterTypedCommand(&info, type); };

    obse->SetOpcodeBase(0x25D0);
    reg(kMQ_mqSetMessageBoxSource);
    reg(kMQ_mqGetSelectedClass, kRetnType_Form);
    reg(kMQ_mqGetHighlightedClass, kRetnType_Form);
    reg(kMQ_Kyoma_Test);
    reg(kMQ_mqGetEnchMenuBaseItem, kRetnType_Form);
    reg(kMQ_mqGetMapMarkers, kRetnType_Array);
    reg(kMQ_mqGetMenuChildFloatValue);
    reg(kMQ_mqGetMenuChildStringValue, kRetnType_String);
    reg(kMQ_mqSetMenuChildFloatValue);
    reg(kMQ_mqSetMenuChildStringValue);
    reg(kMQ_mqGetMenuChildHasTrait);
    reg(kMQ_mqGetMenuChildName, kRetnType_String);
    reg(kMQ_mqGetMenuChildCount);
    reg(kMQ_mqCreateMenuFloatValue);
    reg(kMQ_mqCreateMenuStringValue);
    reg(kMQ_mqGetMenuActiveFloatValue);
    reg(kMQ_mqGetMenuActiveStringValue, kRetnType_String);
    reg(kMQ_mqSetMenuActiveFloatValue);
    reg(kMQ_mqSetMenuActiveStringValue);
    reg(kMQ_mqGetMenuActiveChildIndex);
    reg(kMQ_InsertXML);
    reg(kMQ_mqGetCurrentQuests, kRetnType_Array);
    reg(kMQ_mqGetCompletedQuests, kRetnType_Array);
    reg(kMQ_mqGetActiveQuest, kRetnType_Form);
    reg(kMQ_mqSetActiveQuest);
    reg(kMQ_mqGetQuestCompleted);
    reg(kMQ_mqUncompleteQuest);
    reg(kMQ_mqGetActiveQuestTargets, kRetnType_Array);
    reg(kMQ_InsertXMLTemplate);
    reg(kMQ_mqGetMenuGlobalStringValue, kRetnType_String);
    reg(kMQ_mqSetMenuGlobalStringValue);

    obse->SetOpcodeBase(0x26B0);
    reg(kMQ_mqSetMenuGlobalFloatValue);
    reg(kMQ_mqGetMenuGlobalFloatValue);
    reg(kMQ_ShowGenericMenu);
    reg(kMQ_ShowMagicPopupMenu);
    reg(kMQ_ShowTrainingMenu);
    reg(kMQ_GetGenericButtonPressed);
    reg(kMQ_SetMenuEventHandler);
    reg(kMQ_RemoveMenuEventHandler);
    reg(kMQ_GetMenuEventType, kRetnType_String);
    reg(kMQ_GetFontLoaded);
    reg(kMQ_UpdateLocalMap);
    reg(kMQ_GetLocalMapSeen);
    reg(kMQ_GetWorldMapData, kRetnType_Array);
    reg(kMQ_IsTextEditInUse);
    reg(kMQ_GetMousePos);
    reg(kMQ_SetWorldMapData);
    reg(kMQ_GetWorldMapDoor, kRetnType_Form);
    reg(kMQ_GetTextEditString, kRetnType_String);
    reg(kMQ_ShowTextEditMenu);
    reg(kMQ_SetTextEditString);
    reg(kMQ_tile_GetFloat);
    reg(kMQ_tile_GetString, kRetnType_String);
    reg(kMQ_tile_HasTrait);
    reg(kMQ_GetLoadedFonts, kRetnType_Array);
    reg(kMQ_tile_SetFloat);
    reg(kMQ_tile_SetString);
    reg(kMQ_tile_FadeFloat);
    reg(kMQ_tile_GetInfo);
    reg(kMQ_tile_GetName, kRetnType_String);
    reg(kMQ_GetTextEditBox, kRetnType_String);
    reg(kMQ_GetMouseImage, kRetnType_String);
    reg(kMQ_SetMouseImage);

    obse->SetOpcodeBase(0x27B0);
    reg(kMQ_GetSkillCode);
    reg(kMQ_IncrementPlayerSkillUseF);
    reg(kMQ_TriggerPlayerSkillUseF);
    reg(kMQ_ModPlayerSkillExpF);
    reg(kMQ_GetPlayerSkillUseF);
    reg(kMQ_GetPlayerSkillAdvancesF);
    reg(kMQ_SetPlayerSkillAdvancesF);
    reg(kMQ_GetRequiredSkillExpF);
    reg(kMQ_GetSkillUseIncrementF);
    reg(kMQ_SetSkillUseIncrementF);
    reg(kMQ_GetSkillGoverningAttributeF);
    reg(kMQ_SetSkillGoverningAttributeF);
    reg(kMQ_GetSkillSpecializationF);
    reg(kMQ_SetSkillSpecializationF);
    reg(kMQ_GetAllSkills, kRetnType_Array);
    reg(kMQ_ShowLevelUpMenu);
    reg(kMQ_SetTrainerSkillC);
    reg(kMQ_GetRequiredSkillExpC);
    reg(kMQ_GetSkillSpecializationC);
    reg(kMQ_SetSkillSpecializationC);
    reg(kMQ_GetTrainingMenuSkill);
    reg(kMQ_GetTrainingMenuLevel);
    reg(kMQ_GetTrainingMenuCost);
    reg(kMQ_GetSkillForm, kRetnType_Form);
    reg(kMQ_GetAVSkillMasteryLevelC);
    reg(kMQ_GetAVSkillMasteryLevelF);
    reg(kMQ_tile_GetVar);
    return true;
}

OBSE_REGISTER_EXTENSION(MenuQue_Query, MenuQue_Load);

// ---- hooks

void MenuQueHooks::OnFrame()
{
    // OnOpen/OnClose: a menu slot whose tile changed since the last frame
    UInt32 count = Menu::xMenuList.GetSize();
    if (s_lastMenus.size() < count)
        s_lastMenus.resize(count, nullptr);
    bool bOpen = HasHandlers(kEvt_OnOpen), bClose = HasHandlers(kEvt_OnClose);
    std::vector<PendingEvent> menuEvents;
    for (UInt32 i = 0; i < count; i++)
    {
        Tile* cur = Menu::xMenuList.GetAt(i);
        if (cur == s_lastMenus[i])
            continue;
        if (s_lastMenus[i] && bClose)
            menuEvents.push_back({ kEvt_OnClose, (SInt32)(i + 1001), "", "", 0 });
        if (cur && bOpen)
            menuEvents.push_back({ kEvt_OnOpen, (SInt32)(i + 1001), "", "", 0 });
        s_lastMenus[i] = cur;
    }

    // a closing id only holds for the generic menu ShowGenericMenu opened
    if (s_closingTile && Menu::GetMenuByClass(Interface::eGenericMenu) != s_closingTile)
    {
        s_closingTile = nullptr;
        s_closingID = 0;
    }

    if (menuEvents.empty() && s_pending.empty())
        return;
    menuEvents.insert(menuEvents.end(), std::make_move_iterator(s_pending.begin()), std::make_move_iterator(s_pending.end()));
    s_pending.clear();
    for (const PendingEvent& e : menuEvents)
        Dispatch(e);
}

void MenuQueHooks::OnClick(Tile* apTarget)
{
    QueueTileEvent(kEvt_OnClick, apTarget);
}

void MenuQueHooks::OnMouseover(Tile* apTarget)
{
    QueueTileEvent(kEvt_OnMouseover, apTarget);
}

bool MenuQueHooks::OnGenericClick(Tile* apMenuTile, SInt32 aiID)
{
    if (aiID != -1)
        s_genericButton = aiID;
    return s_closingID > 0 && apMenuTile == s_closingTile && aiID != s_closingID;
}

void MenuQueHooks::LoadStrings(Tile* apStringRoot)
{
    if (!apStringRoot)
        return;
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA("Data\\Menus\\Strings\\*.xml", &fd);
    if (h == INVALID_HANDLE_VALUE)
        return;
    std::vector<std::string> files;
    do
    {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            files.push_back(fd.cFileName);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    std::sort(files.begin(), files.end(), [](const std::string& a, const std::string& b) { return _stricmp(a.c_str(), b.c_str()) < 0; });
    for (const std::string& name : files)
    {
        std::string path = "Data\\Menus\\Strings\\" + name;
        if (!FileExists(path.c_str()))
            continue;
        Tile* tile = apStringRoot->ReadFile(path.c_str());
        _MESSAGE("MenuQue: strings %s %s", path.c_str(), tile ? "loaded" : "failed");
    }
}

void MenuQueHooks::OnTextEditing(EditableTextField* apField, bool abEditing)
{
    if (abEditing)
        s_editingField = apField;
    else if (s_editingField == apField)
    {
        const char* text = apField->GetEnteredText();
        s_lastEditText = text ? text : "";
        s_editingField = nullptr;
    }
}
