#include "OBSE/obse_prefix.h"
// Start-up, the main loop hook and the save/load hooks, called directly by the game (OBSE/Hooks.h).
#include "OBSE/Hooks.h"
#include "OBSE/CommandTable.h"
#include "OBSE/GameAPI.h"
#include "OBSE/Settings.h"
#include "OBSE/Serialization.h"
#include "OBSE/InternalSerialization.h"
#include "OBSE/PluginManager.h"
#include "OBSE/ThreadLocal.h"
#include "OBSE/EventManager.h"
#include "OBSE/StringVar.h"
#include "OBSE/ArrayVar.h"
#include "OBSE/Utilities.h"
#include "OBSE/Hooks_Gameplay.h"
#include "OBSE/InventoryReference.h"
#include "OBSE/Commands_MiscReference.h"
#include "TESShared/TESScriptShared.h"
#include "OBSE/ScriptUtils.h"
#include "OBSE/MenuQue.h"

IDebugLog gLog("obse.log");

extern SCRIPT_FUNCTION flow[];

UInt32 g_gameLoaded = 0;
DWORD g_mainThreadID = 0;
static bool s_initialized;

void OBSEHooks::Init()
{
	_MESSAGE("OBSE: initialize (version = %d.%d %08X)", OBSE_VERSION_INTEGER, OBSE_VERSION_INTEGER_MINOR, OBLIVION_VERSION_1_2_416);

	InitializeSettings();
	MersenneTwister::init_genrand(GetTickCount());

	// the editor accepted string_var and array_var as aliases of long and float (obse_editor)
	flow[FLOW_LONG - FLOW_BEGIN].pShortName = "string_var";
	flow[FLOW_FLOAT - FLOW_BEGIN].pShortName = "array_var";

	CommandTable::Init();
	Init_CoreSerialization_Callbacks();
	ThreadLocalData::Init();
	EventManager::Init();

	s_initialized = true;
	_MESSAGE("OBSE: %d script commands", g_scriptCommands.GetMaxID() - 0x1000);
}

void OBSEHooks::OnFrame()
{
	if (!s_initialized)
		return;

	if (!g_mainThreadID)
	{
		g_mainThreadID = GetCurrentThreadId();
		PluginManager::Dispatch_Message(0, OBSEMessagingInterface::kMessage_GameInitialized, NULL, 0, NULL);
	}

	// clean up any temp arrays/strings
	g_ArrayMap.Clean();
	g_StringMap.Clean();
	// refs queued by DeleteReference
	DoDeferredDelete();
	// inventory references live for one frame
	if (InventoryReference::HasData())
		InventoryReference::Clean();

	EventManager::Tick();
	MenuQueHooks::OnFrame();	// [MQ:M03] menu open/close polling, queued menu events
}

SCRIPT_FUNCTION* OBSEHooks::GetFunctionDef(UInt32 auiOpcode)
{
	if (!s_initialized)
		return NULL;
	SCRIPT_FUNCTION* cmd = g_scriptCommands.GetByOpcode(auiOpcode);
	// padding entries have no name and no handler of their own
	return (cmd && cmd->pFunctionName && cmd->pFunctionName[0]) ? cmd : NULL;
}

// all zero: no condition function, no parameters
static SCRIPT_FUNCTION s_noFunction;

SCRIPT_FUNCTION* OBSEHooks::ConditionFunction(UInt32 index)
{
	if (index < SCRIPT_FUNCTION_COUNT)
		return &scriptFunctions[index];
	SCRIPT_FUNCTION* cmd = GetFunctionDef(index + 0x1000);
	return cmd ? cmd : &s_noFunction;
}

UInt32 OBSEHooks::ConditionFunctionCount()
{
	return s_initialized ? g_scriptCommands.GetMaxID() - 0x1000 : SCRIPT_FUNCTION_COUNT;
}

SCRIPT_FUNCTION* OBSEHooks::GetFunctionByName(const char* apName)
{
	if (!s_initialized || !apName || !apName[0])
		return NULL;
	return g_scriptCommands.GetByName(apName);
}

// TESSaveLoadGame (OBSE's Hooks_SaveLoad)

void OBSEHooks::SaveGame(const char* apPath)
{
	_MESSAGE("DoSaveGameHook: %s", apPath);
	Serialization::HandleSaveGame(apPath);
}

void OBSEHooks::PreLoadGame(const char* apPath)
{
	Serialization::HandlePreloadGame(apPath);
}

static std::string s_loadPath;

void OBSEHooks::LoadGame(const char* apPath)
{
	g_gameLoaded = 1;
	_MESSAGE("DoLoadGameHook: %s", apPath);
	s_loadPath = apPath;
	Serialization::HandleLoadGame(apPath);
	EventManager::HandleOBSEMessage(OBSEMessagingInterface::kMessage_LoadGame, (void*)apPath);
}

void OBSEHooks::PostLoadGame(bool abLoaded)
{
	Serialization::HandlePostLoadGame(abLoaded);
	EventManager::HandleOBSEMessage(OBSEMessagingInterface::kMessage_PostLoadGame, (void*)abLoaded);
}

void OBSEHooks::DeleteGame(const char* apPath)
{
	_MESSAGE("DeleteGameHook: %s", apPath);
	Serialization::HandleDeleteGame(apPath);
}

void OBSEHooks::RenameGame(const char* apOldPath, const char* apNewPath)
{
	_MESSAGE("RenameGameHook: %s -> %s", apOldPath, apNewPath);
	Serialization::HandleRenameGame(apOldPath, apNewPath);
}

void OBSEHooks::NewGame()
{
	_MESSAGE("HandleNewGameHook");

	// sent here: Serialization::HandleNewGame() also runs for a save without a co-save, which is not a new game
	EventManager::HandleEvent(EventManager::kEventID_OnNewGame, nullptr, nullptr);

	g_gameLoaded = 1;
	Serialization::HandleNewGame();
}

// Harness: writes the OBSE command table for the smoke test generator (toolchain/tools/obse_smoke.py).
// One line per command: opcode, name, ref flag, return type, expression-parsed flag, params as type:optional.
static char ObseParamCode(SCRIPT_PARAM_TYPE t)
{
	if (t == kOBSEParamType_Number) return 'N';
	if (t == kOBSEParamType_Boolean) return 'B';
	if (t == kOBSEParamType_String) return 'S';
	if (t == kOBSEParamType_Form) return 'F';
	if (t == kOBSEParamType_Array) return 'A';
	if (t == kOBSEParamType_ArrayElement) return 'E';
	if (t == kOBSEParamType_ArrayIndex) return 'I';
	if (t == kOBSEParamType_BasicType) return 'T';
	if (t == kOBSEParamType_FormOrNumber) return 'O';
	if (t == kOBSEParamType_StringVar) return 'V';
	if (t == kOBSEParamType_ArrayVar) return 'R';
	if (t == kOBSEParamType_NoTypeCheck) return 'X';
	return '?';
}

void OBSEHooks::DumpCommands(const char* path)
{
	FILE* f = fopen(path, "w");
	if (!f)
		return;
	for (UInt32 op = 0x1400; op < g_scriptCommands.GetMaxID(); op++)
	{
		SCRIPT_FUNCTION* cmd = g_scriptCommands.GetByOpcode(op);
		if (!cmd || !cmd->pFunctionName || !cmd->pFunctionName[0])
			continue;
		bool bExpr = cmd->pCompileFunction == Cmd_Expression_Parse;
		fprintf(f, "%04X\t%s\t%d\t%d\t%d\t", op, cmd->pFunctionName, cmd->bReferenceFunction ? 1 : 0,
			(int)g_scriptCommands.GetReturnType(cmd), bExpr ? 1 : 0);
		for (UInt32 i = 0; i < cmd->sParamCount && cmd->pParameters; i++)
		{
			const SCRIPT_PARAMETER& p = cmd->pParameters[i];
			if (bExpr)
				fprintf(f, "%s%c:%d", i ? "," : "", ObseParamCode(p.eParamType), p.bOptional ? 1 : 0);
			else
				fprintf(f, "%s%d:%d", i ? "," : "", (int)p.eParamType, p.bOptional ? 1 : 0);
		}
		fputc('\n', f);
	}
	fclose(f);
}
