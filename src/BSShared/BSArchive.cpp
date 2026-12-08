// File src: OR PDB (W:/Altar/Oblivion/Sources/BSShared/BSArchive.cpp).
#include "TESShared/FileIO/FileFinder.h"
#include "BSShared/BSArchive.h"
#include "TESShared/FileIO/BSFileLoader.h"
#include "Gamebryo2.0/CORELIBS/NiAnimation/NiBoneLODController.h"
#include "Gamebryo2.0/CORELIBS/NiCollision/NiBoundingVolume.h"
#include "Gamebryo2.0/CORELIBS/NiCollision/NiPick.h"
#include "Gamebryo2.0/CORELIBS/NiDX9Renderer/NiD3DPass.h"
#include "Gamebryo2.0/CORELIBS/NiDX9Renderer/NiD3DTextureStage.h"
#include "Gamebryo2.0/CORELIBS/NiDX9Renderer/NiDX9Renderer.h"
#include "Gamebryo2.0/CORELIBS/NiDX9Renderer/NiVBBlock.h"
#include "Gamebryo2.0/CORELIBS/NiDX9Renderer/NiVBChip.h"
#include "Gamebryo2.0/CORELIBS/NiDX9Renderer/NiVBDynamicSet.h"
#include "Gamebryo2.0/CORELIBS/NiMain/NiAVObject.h"
#include "Gamebryo2.0/CORELIBS/NiMain/NiNode.h"
#include "Gamebryo2.0/CORELIBS/NiMain/NiObjectGroup.h"
#include "Gamebryo2.0/CORELIBS/NiMain/NiSmartPointer.h"
#include "Gamebryo2.0/CORELIBS/NiMain/NiTArray.h"
#include "Gamebryo2.0/CORELIBS/NiMain/NiTList.h"
#include "Gamebryo2.0/CORELIBS/NiMain/NiTMapBase.h"
#include "Gamebryo2.0/CORELIBS/NiMain/NiTPointerAllocator.h"
#include "Gamebryo2.0/CORELIBS/NiMain/NiTPointerMap.h"
#include "Gamebryo2.0/CORELIBS/NiMain/NiTStringMap.h"
#include "Gamebryo2.0/CORELIBS/NiMain/NiViewerStrings.h"
#include "Gamebryo2.0/CORELIBS/NiSystem/NiFile.h"
#include <io.h>
#include <mbstring.h>
#include "Oblivion/Interface/Tile.h"
#include "TESShared/MessageHandler.h"
#include "SDK/BSMemory/MemoryHeap.h"
#include "SDK/zlib/zlib121/zlib.h"
#include <stdlib.h>
#ifdef XENON
#include "Oblivion/Misc/XFileCache.h"
#endif
#include <string.h>
#include <sys/stat.h>
#include "TESShared/FileIO/Archive.h"
#include "TESShared/RegionSystem/TESRegion.h"
#include "TESShared/Havok/XBlendSettings.h"
#include "TESShared/Settings/XINISetting.h"
#include "TESShared/Settings/XRegSetting.h"
#include "TESShared/Settings/Setting.h"
#include "TESShared/TESModel.h"
#include "TESShared/TESObjectREFR.h"
#include "TESShared/TESTexture.h"
#include "Types.h"



// INIT PC1.2.1 0x009DAC50 XB1.2.1 ? PC1.2 0x009DA970 PC1.1 0x0099D730 PC1.0 0x0099AC70 XB1.0 ?.
// DEST PC1.2.1 0x00A17B70 XB1.2.1 ? PC1.2 0x00A17890 PC1.1 0x009EFC80 PC1.0 0x009DE630 XB1.0 ?.
// GLOBAL PC1.2.1 0x00B0472C XB1.2.1 ? PC1.2 0x00B0472C PC1.1 0x00AEBE48 PC1.0 0x00AD5E08 XB1.0 ?. Name src: EXE
SettingT<RegSettingCollection> reg_sBasePath("sBasePath", ".\\");

// GLOBAL PC1.2.1 0x00B0555C XB1.2.1 ? PC1.2 0x00B0555C PC1.1 0x00AED7D4 PC1.0 0x00AD7754 XB1.0 ?. Name src: OR PDB
extern SettingT<INISettingCollection> sLocalMasterPath;
extern void (Error)(const char* format, ...);
extern void (SendInitFlowMessage)(const char* format, ...);

// Name src: inferred.
// FUNCTION PC1.2.1 0x0042BA60 XB1.2.1 ? PC1.2 0x0042B870 PC1.1 0x0042A200 PC1.0 0x0042A350 XB1.0 ?.
void* BSArchiveZlibAllocate(void* opaque, UInt32 items, UInt32 size)
{
    return g_formHeap.AllocateMemory(items * size, 1);
}

// Name src: inferred.
// FUNCTION PC1.2.1 0x0042BA80 XB1.2.1 ? PC1.2 0x0042B890 PC1.1 0x0042A220 PC1.0 0x0042A370 XB1.0 ?.
void BSArchiveZlibFree(void* opaque, void* address)
{
    g_formHeap.FreeIfNotNull(address);
}

#ifdef XENON
// Reads at least this large that start on a sector go straight to the destination (set at startup).
// GLOBAL PC1.2.1 - XB1.2.1 0x82A6F460 PC1.2 - PC1.1 - PC1.0 - XB1.0 ?. Name src: inferred
UInt32 g_uiArchiveDirectReadSize;
#endif

// Name src: inferred.
// FUNCTION PC1.2.1 0x0042C4A0 XB1.2.1 0x821455D8 PC1.2 0x0042C240 PC1.1 0x0042A970 PC1.0 0x0042AAB0 XB1.0 ?.
UInt32 ArchiveFile::ReadBuffered(void* destination, UInt32 bytes)
{
#ifdef XENON // DVD reads are refilled on 2KB sector boundaries; large aligned reads bypass the buffer
    UInt32 total = 0;
    UInt32 available = m_uiBufferReadSize - m_uiPos;
    if (bytes > available)
    {
        if (available > 0)
        {
            memcpy(destination, m_pBuffer + m_uiPos, available);
            destination = static_cast<UInt8*>(destination) + available;
            bytes -= available;
            total = available;
        }
        Flush();
        while (bytes)
        {
            UInt32 position = iTrueFilePos + total + iArchiveOffset;
            SInt32 sectorStart = (position & ~0x7FF) - position;
            if (!sectorStart && bytes > g_uiArchiveDirectReadSize && !((UInt32)destination & 3))
            {
                UInt32 read = ReadFromArchive(destination, bytes / g_uiArchiveDirectReadSize * g_uiArchiveDirectReadSize, total);
                destination = static_cast<UInt8*>(destination) + read;
                total += read;
                bytes -= read;
            }
            else
            {
                m_uiPos = -sectorStart;
                m_uiBufferReadSize = ReadFromArchive(m_pBuffer, m_uiBufferAllocSize, total + sectorStart);
                if (!m_uiBufferReadSize)
                    break;
                available = m_uiBufferReadSize - m_uiPos;
                if (bytes <= available)
                {
                    memcpy(destination, m_pBuffer + m_uiPos, bytes);
                    m_uiPos += bytes;
                    return total + bytes;
                }
                memcpy(destination, m_pBuffer + m_uiPos, available);
                bytes -= available;
                total += available;
                destination = static_cast<UInt8*>(destination) + (m_uiBufferReadSize - m_uiPos);
            }
        }
        return total;
    }
    memcpy(destination, m_pBuffer + m_uiPos, bytes);
    m_uiPos += bytes;
    return bytes;
#else
    UInt32 total = 0;
    UInt32 available = m_uiBufferReadSize - m_uiPos;
    if (bytes > available)
    {
        if (available > 0)
        {
            memcpy(destination, m_pBuffer + m_uiPos, available);
            destination = static_cast<UInt8*>(destination) + available;
            bytes -= available;
            total = available;
        }
        m_uiBufferReadSize = 0;
        m_uiPos = 0;
        if (bytes > m_uiBufferAllocSize)
            return ReadFromArchive(destination, bytes, total) + total;

        m_uiBufferReadSize = ReadFromArchive(m_pBuffer, m_uiBufferAllocSize, total);
        if (m_uiBufferReadSize < bytes)
            bytes = m_uiBufferReadSize;
    }
    memcpy(destination, m_pBuffer + m_uiPos, bytes);
    m_uiPos += bytes;
    return bytes + total;
#endif
}

// Name src: inferred.
// FUNCTION PC1.2.1 0x0042BB20 XB1.2.1 ? PC1.2 0x0042B960 PC1.1 0x0042AE90 PC1.0 0x0042ACD0 XB1.0 ?.
bool ArchiveFile::Exists()
{
    return pArchive != 0;
}

// Name & args src: OR PDB.
// FUNCTION PC1.2.1 F0x0042C8C0 XB1.2.1 ? PC1.2 F0x0042C660 PC1.1 F0x0042AE70 PC1.0 F0x0042AFC0 XB1.0 ?.
UInt32 CompressedArchiveFile::Read(BSStringT<wchar_t>& arString, UInt32 aiMaxLength)
{
    Error("This function has not been written yet.");
    return 0;
}

// FUNCTION PC1.2.1 0x0042BD20 XB1.2.1 ? PC1.2 0x0042BAC0 PC1.1 0x0042A390 PC1.0 0x0042A4E0 XB1.0 ?.
BSFileEntry::BSFileEntry() : iSize(0), iOffset(0) {}

// FUNCTION PC1.2.1 F0x0042BD20 XB1.2.1 ? PC1.2 F0x0042BAC0 PC1.1 F0x0042A3D0 PC1.0 F0x0042A520 XB1.0 ?.
BSDirectoryEntry::BSDirectoryEntry() : iFiles(0), pFiles(0) {}

// Name & args src: FNV PDB.
// FUNCTION PC1.2.1 0x0042F4C0 XB1.2.1 0x821417E0 PC1.2 0x0042F220 PC1.1 0x0042DA60 PC1.0 0x0042DB10 XB1.0 ?.
extern SettingT<INISettingCollection> bArchiveSkyBSA;  // Archive.cpp

Archive* ArchiveManager::OpenArchive(const char* apArchiveName, UInt16 aiForceArchiveType,
    bool abInvalidateOtherArchives)
{
#ifdef XENON // a missing archive is a disc read error; archives copied to the cache partition open from there
    if (!ArchiveManager::bUseArchives.uValue.b)
        return 0;

    char resolvedPath[260];
    if (!FileFinder::pFinder || !FileFinder::pFinder->Exist(apArchiveName, resolvedPath, 1, 0xFFFFFFFF))
    {
        NiFile::InvokeReadErrorFunc(0);
        return 0;
    }

    char openPath[260];
    if (pXFileCache->IsEntryCached(resolvedPath))
    {
        strcpy(openPath, "cache:\\");
        strcat(openPath, resolvedPath + 3);
    }
    else
        strcpy(openPath, resolvedPath);

    Archive* archive = new Archive(openPath, 0x40000, false,
        abInvalidateOtherArchives);
#else
    if (!ArchiveManager::bUseArchives.uValue.b || !FileFinder::pFinder)
        return 0;

    char resolvedPath[260];
    if (!FileFinder::pFinder->Exist(apArchiveName, resolvedPath, 1, 0xFFFFFFFF))
        return 0;

    Archive* archive = new Archive(resolvedPath, 0x40000, false,
        abInvalidateOtherArchives);
#endif
    if (!archive || !archive->m_bGood || (archive->cArchiveFlags & 1))
    {
        delete archive;
        return 0;
    }

    if (!pArchiveList)
        pArchiveList = new BSSimpleList<Archive*>;
    if (bArchiveSkyBSA.uValue.b)
        pArchiveList->AddHead(archive);  // the latest archive is searched first
    else
        pArchiveList->Append(archive);
    if (aiForceArchiveType)
        *reinterpret_cast<UInt16*>(&archive->iArchiveType) = aiForceArchiveType;
    return archive;
}

// Name src: OR PDB.
// FUNCTION PC1.2.1 F0x0042BB50 XB1.2.1 ? PC1.2 F0x0042B950 PC1.1 F0x0042AC00 PC1.0 F0x0042AD50 XB1.0 ?.
UInt32 CompressedArchiveFile::GetSize()
{
    return iUncompressedFileSize;
}

// Name src: inferred.
// FUNCTION PC1.2.1 0x00431180 XB1.2.1 0x82149468 PC1.2 0x00430EC0 PC1.1 0x004315F0 PC1.0 0x004316A0 XB1.0 ?.
void ResolveRelativePath(const char* apBase, const char* apRelative, char* apOut)
{
    char acBuffer[260];
    char* pDir;
    apOut[0] = 0;
    _splitpath(apBase, 0, acBuffer, 0, 0);
    pDir = acBuffer;
    size_t uiLen = strlen(acBuffer);
    if (acBuffer[uiLen - 1] == '\\')
        acBuffer[uiLen - 1] = 0;
    if (strncmp(apRelative, "..\\", 3) == 0)
    {
        do
        {
            char* pEnd = pDir;
            for (int i = (int)strlen(pDir) - 1; i > 0; --i)
            {
                if (pDir[i] == '\\')
                {
                    pEnd = pDir + i;
                    break;
                }
            }
            if (pEnd)
            {
                *pEnd = 0;
                apRelative += 3;
            }
            else
            {
                pDir = "";
            }
        } while (strncmp(apRelative, "..\\", 3) == 0);
        strcat(apOut, pDir);
        strcat(apOut, "\\");
        strcat(apOut, apRelative);
    }
    else
    {
        strcpy(apOut, apRelative);
    }
}

#include "Gamebryo2.0/CORELIBS/NiMain/NiTArrayImpl.h"
#include <ctype.h>
#include "Gamebryo2.0/CORELIBS/NiMain/NiTexture.h"
#include <intrin.h>
#include "TESShared/BSTexturePalette.h"
#include "TESShared/GlobalFunc.h"












// Name src: Gamebryo 1.2.2.6.
// FUNCTION PC1.2.1 0x0042BB90 XB1.2.1 0x82210130 PC1.2 0x00431060 PC1.1 0x0087EDA0 PC1.0 0x0070D8E0 XB1.0 ?.
template void NiTArray<unsigned int>::SetAt(unsigned int index,
    const unsigned int& element);

// Name src: inferred.
// FUNCTION PC1.2.1 F0x0069D990 XB1.2.1 ? PC1.2 F0x004D9B30 PC1.1 F0x0055F310 PC1.0 F0x006E2710 XB1.0 ?.
bool CheckFileOverride(const char* apFile)
{
    return false;
}

// FUNCTION PC1.2.1 0x00431340 XB1.2.1 0x825A9C00 PC1.2 0x004310F0 PC1.1 0x00431810 PC1.0 0x004318C0 XB1.0 ?.
template class NiTArray<char const * >;

// FUNCTION PC1.2.1 0x00431320 XB1.2.1 ? PC1.2 0x004310D0 PC1.1 0x004317F0 PC1.0 0x004318A0 XB1.0 ?.
