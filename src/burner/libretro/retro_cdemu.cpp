// CD emulation

#include "retro_common.h"

#if defined(BUILD_NEOGEO) || defined(BUILD_PCE) || defined(BUILD_MEGADRIVE)
#include "cd_interface.h"
#include "burner.h"
#include "burnint.h"
#ifdef INCLUDE_CHD_SUPPORT
#include "cd_chd.h"
#endif

// libretro wrapper for dprint function

#define DPRINTF_BUFFER_SIZE 512
char dprintf_buf[DPRINTF_BUFFER_SIZE];
static INT32 __cdecl libretro_dprintf(TCHAR* szFormat, ...)
{
	va_list vp;
	va_start(vp, szFormat);
	int rc = vsnprintf(dprintf_buf, DPRINTF_BUFFER_SIZE, szFormat, vp);
	va_end(vp);

	if (rc >= 0)
		log_cb(RETRO_LOG_INFO, dprintf_buf);

	return rc;
}
#define dprintf libretro_dprintf

// variables from src/intf/cd/cd_interface.cpp

bool bCDEmuOkay = false;
CDEmuStatusValue CDEmuStatus;
TCHAR CDEmuImage[MAX_PATH];
UINT8 CDEmuImageTOCSHA1[MAX_PATH] = { 0, };

static INT32 bCDEmuTraySupported = 0;
static INT32 bCDEmuTrayOpen = 0;
static INT32 bCDEmuChanging = 0;
static UINT32 nCDEmuDiscChanges = 0;

// variables from cd_img.h
// we don't need to share them across files so it's fine if they are not in a header

#define CDIMAGE_MAX_TRACKS       (99)
#define CDIMAGE_MAX_SOURCE_FILES (CDIMAGE_MAX_TRACKS + 2)

enum {
	CDIMAGE_TRACK_AUDIO = 0,
	CDIMAGE_TRACK_MODE1_2048,
	CDIMAGE_TRACK_MODE1_2352,
	CDIMAGE_TRACK_MODE2_2336,
	CDIMAGE_TRACK_MODE2_2352
};

struct CDImageTrack {
	INT32 nNumber;
	INT32 nType;
	INT32 nControl;
	INT32 nStartLBA;
	INT32 nIndex0LBA;
	INT32 nIndex1LBA;
	INT32 nPregap;
	INT32 nSectors;
	INT32 nSectorSize;
	INT32 nUserOffset;
	INT32 nUserSize;
	const TCHAR* szPath;
};

#define cdimgFseek fseek
#define cdimgFtell ftell

// cd_img internal functions, no deps to interface.cpp/cd_interface.cpp, shared with standalone

#include "cd_img.inc"

// our simplified version of src/intf/cd/cd_interface.cpp

INT32 CDEmuExit() {
	if (!bCDEmuOkay) {
		return 1;
	}
	bCDEmuOkay = false;
	return cdimgExit();
}
INT32 CDEmuInit() {
	INT32 nRet;
	CDEmuStatus = idle;
	if (!bCDEmuChanging) {
		bCDEmuTraySupported = 0;
		bCDEmuTrayOpen = 0;
	}
	if ((nRet = cdimgInit()) == 0) {
		bCDEmuOkay = true;
	}
	return nRet;
}
INT32 CDEmuStop() {
	if (!bCDEmuOkay) {
		return 1;
	}
	return cdimgStop();
}
INT32 CDEmuPlay(UINT8 M, UINT8 S, UINT8 F) {
	if (!bCDEmuOkay) {
		return 1;
	}
	return cdimgPlay(M, S, F);
}
INT32 CDEmuLoadSector(INT32 LBA, char* pBuffer) {
	if (!bCDEmuOkay) {
		return 0;
	}
	return cdimgLoadSector(LBA, pBuffer);
}
INT32 CDEmuReadDataSector(INT32 nLba, UINT8* pBuffer)
{
	if (!bCDEmuOkay) {
		return 1;
	}
	return cdimgReadDataSector(nLba, pBuffer);
}
UINT8* CDEmuReadTOC(INT32 track) {
	if (!bCDEmuOkay) {
		return NULL;
	}
	return cdimgReadTOC(track);
}
UINT8* CDEmuReadQChannel() {
	if (!bCDEmuOkay) {
		return NULL;
	}
	return cdimgReadQChannel();
}
INT32 CDEmuGetSoundBuffer(INT16* buffer, INT32 samples) {
	if (!bCDEmuOkay) {
		return 1;
	}
	return cdimgGetSoundBuffer(buffer, samples);
}
INT32 CDEmuSetVolume(double dVolume) {
	if (!bCDEmuOkay) {
		return 1;
	}
	return cdimgSetVolume(dVolume);
}
INT32 CDEmuGetCurrentLBA() {
	if (!bCDEmuOkay) {
		return 0;
	}
	return cdimgGetCurrentLBA();
}
INT32 CDEmuScan(INT32 nAction, INT32 *pnMin)
{
	if (!bCDEmuOkay) {
		return 1;
	}
	return cdimgScan(nAction, pnMin);
}
INT32 CDEmuReadRawSector(INT32 nLba, UINT8* pBuffer)
{
	if (!bCDEmuOkay) {
		return 1;
	}
	return cdimgReadRawSectorAbs(nLba, pBuffer);
}
INT32 CDEmuGetTrackInfo(INT32 nTrack, INT32* pnStartLBA, INT32* pnAudio, INT32* pnPregap)
{
	if (!bCDEmuOkay) {
		return 1;
	}
	return cdimgGetTrackInfo(nTrack, pnStartLBA, pnAudio, pnPregap);
}
INT32 CDEmuGetTrackCount()
{
	INT32 nCount = 0;
	while (nCount < 99 && CDEmuGetTrackInfo(nCount, NULL, NULL) == 0) {
		nCount++;
	}
	return nCount;
}
INT32 CDEmuGetSectorCount()
{
	if (!bCDEmuOkay) {
		return 0;
	}
	return cdimgGetSectorCountAbs();
}

// disc swapping, same as src/intf/cd/cd_interface.cpp

void CDEmuSetTraySupported(INT32 bSupported)
{
	bCDEmuTraySupported = bSupported ? 1 : 0;
}

INT32 CDEmuIsTraySupported()
{
	return bCDEmuTraySupported;
}

INT32 CDEmuChangeImage(const TCHAR* pszImage)
{
	TCHAR szPrevious[MAX_PATH];

	if (pszImage == NULL || _tcslen(pszImage) >= MAX_PATH) {
		return 1;
	}

	_tcscpy(szPrevious, CDEmuImage);

	bCDEmuChanging = 1;
	CDEmuExit();
	_tcscpy(CDEmuImage, pszImage);

	if (CDEmuInit()) {
		_tcscpy(CDEmuImage, szPrevious);
		CDEmuInit();
		bCDEmuChanging = 0;
		return 1;
	}
	bCDEmuChanging = 0;

	nCDEmuDiscChanges++;

	return 0;
}

void CDEmuSetTrayOpen(INT32 bOpen)
{
	bCDEmuTrayOpen = bOpen ? 1 : 0;
}

INT32 CDEmuIsTrayOpen()
{
	return bCDEmuTrayOpen;
}

UINT32 CDEmuGetDiscChanges()
{
	return nCDEmuDiscChanges;
}

#endif
