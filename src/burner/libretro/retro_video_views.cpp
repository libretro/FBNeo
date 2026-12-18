// Layered artwork through RETRO_ENVIRONMENT_SET_VIDEO_VIEWS: out = Add + Mul * (Under + game),
// as BurnArtworkGetLayers() asks. The layers are in the driver's orientation, like the frame.

#include "retro_common.h"
#include "retro_video_views.h"

#include <string.h>

#define VIEWS_LAYERS		3
#define VIEWS_RECT_MAX		64.0f		// a LAYER's rectangle is from -64 to 64 of its root's extent

static const unsigned nViewsNeeded = RETRO_VIDEO_VIEWS_STATUS_PRESENTS | RETRO_VIDEO_VIEWS_STATUS_SCREENS | RETRO_VIDEO_VIEWS_STATUS_IMAGES;

// the names show in the frontend's screen settings
static const struct {
	const char *szName;
	unsigned nBlend;
} ViewsLayers[VIEWS_LAYERS] = {
	{ "Artwork Under",				RETRO_VIDEO_SCREEN_BLEND_ADD },
	{ "Artwork Over (Multiply)",	RETRO_VIDEO_SCREEN_BLEND_MULTIPLY },
	{ "Artwork Over (Add)",			RETRO_VIDEO_SCREEN_BLEND_ADD },
};

struct ViewsHeldImage {
	bool bHeld;						// the frontend holds this layer's image, under nSerial
	unsigned nSerial;
	INT32 nBurnSerial;				// the layer's burn serial (nSerialUnder / nSerialOver) it was sent at
	INT32 nWidth, nHeight;
};

static ViewsHeldImage ViewsHeld[VIEWS_LAYERS];
static unsigned nViewsSerial = 0;
static unsigned nViewsStatus = 0;
static bool bViewsRejected = false;		// the frontend refused or left out the layers under nViewsRejectedStatus
static unsigned nViewsRejectedStatus = 0;
static bool bViewsMapSent = false;
static bool bViewsStatusUnknown = false;	// GET_VIDEO_VIEWS_STATUS returned false

// false means the frontend doesn't know the call: asking again every frame would only fill its log
static unsigned query_views_status(void)
{
	unsigned nStatus = 0;
	if (bViewsStatusUnknown || environ_cb == NULL)
		return 0;
	if (!environ_cb(RETRO_ENVIRONMENT_GET_VIDEO_VIEWS_STATUS, &nStatus)) {
		bViewsStatusUnknown = true;
		nStatus = 0;
	}
	return nStatus;
}

static bool blend_supported(unsigned nStatus, unsigned nBlend)
{
	return (nStatus & (RETRO_VIDEO_VIEWS_STATUS_BLEND_ALPHA << nBlend)) != 0;
}

// 0 is skipped: a zeroed image struct never names an image the frontend holds
static unsigned next_serial(void)
{
	if (++nViewsSerial == 0)
		nViewsSerial = 1;
	return nViewsSerial;
}

static bool in_rect_range(float f)
{
	return f >= -VIEWS_RECT_MAX && f <= VIEWS_RECT_MAX;
}

// the core composites the artwork itself until the status changes or the game is reloaded
static void views_reject(const char *szWhy, unsigned nLeftOut)
{
	if (!bViewsRejected) {
		if (nLeftOut)
			HandleMessage(RETRO_LOG_WARN, "[FBNeo] video_views: %s (0x%x), compositing the artwork in the core\n", szWhy, nLeftOut);
		else
			HandleMessage(RETRO_LOG_WARN, "[FBNeo] video_views: %s, compositing the artwork in the core\n", szWhy);
	}
	bViewsRejected = true;
	nViewsRejectedStatus = nViewsStatus;
}

// the layers' rectangle in the game screen's extent (0 - 1): false if the frontend can't place it
static bool layer_rect(const BurnArtworkLayers *pLayers, float *x, float *y, float *w, float *h)
{
	if (pLayers->nScreenW <= 0 || pLayers->nScreenH <= 0 || pLayers->nWidth <= 0 || pLayers->nHeight <= 0)
		return false;

	float fX = -(float)pLayers->nScreenX / (float)pLayers->nScreenW;
	float fY = -(float)pLayers->nScreenY / (float)pLayers->nScreenH;
	float fW = (float)pLayers->nWidth / (float)pLayers->nScreenW;
	float fH = (float)pLayers->nHeight / (float)pLayers->nScreenH;
	if (!in_rect_range(fX) || !in_rect_range(fY) || !in_rect_range(fW) || !in_rect_range(fH))
		return false;

	*x = fX;
	*y = fY;
	*w = fW;
	*h = fH;
	return true;
}

// the frontend refuses a map whose rectangle is out of range, and leaves out a layer that has no
// image: checked first, so the core doesn't enter layered mode only to fall back out of it
static bool layers_placed(const BurnArtworkLayers *pLayers, float *x, float *y, float *w, float *h)
{
	if (layer_rect(pLayers, x, y, w, h) && pLayers->nPitch >= pLayers->nWidth && pLayers->pUnder && pLayers->pMul && pLayers->pAdd)
		return true;

	views_reject("the artwork can't be placed around the game screen", 0);
	return false;
}

// false is a rejection like the others, so retro_run() doesn't try layered mode again every frame
bool VideoViewsLayersFit(void)
{
	BurnArtworkLayers Layers;
	float fX, fY, fW, fH;

	if (!BurnArtworkGetLayers(&Layers)) {
		views_reject("no artwork layers", 0);
		return false;
	}
	return layers_placed(&Layers, &fX, &fY, &fW, &fH);
}

float VideoViewsGameAspect(const BurnArtworkLayers *pLayers, INT32 nAspectX, INT32 nAspectY, bool bVertical)
{
	// the layers are in the driver's orientation, the aspect in the display's
	double fW  = bVertical ? pLayers->nHeight : pLayers->nWidth;
	double fH  = bVertical ? pLayers->nWidth : pLayers->nHeight;
	double fSW = bVertical ? pLayers->nScreenH : pLayers->nScreenW;
	double fSH = bVertical ? pLayers->nScreenW : pLayers->nScreenH;
	if (fW <= 0 || fH <= 0 || fSW <= 0 || fSH <= 0 || nAspectX <= 0 || nAspectY <= 0)
		return 0.0f;

	return (float)(((double)nAspectX / nAspectY) * (fSW / fW) / (fSH / fH));
}

bool VideoViewsWantLayered(void)
{
	nViewsStatus = query_views_status();
	if (bViewsRejected && nViewsStatus != nViewsRejectedStatus)
		bViewsRejected = false;

	if ((nViewsStatus & nViewsNeeded) != nViewsNeeded)
		return false;
	for (INT32 i = 0; i < VIEWS_LAYERS; i++) {
		if (!blend_supported(nViewsStatus, ViewsLayers[i].nBlend))
			return false;
	}

	return !bViewsRejected;
}

void VideoViewsClear(void)
{
	if (!bViewsMapSent)
		return;

	// refused: the map and its images stay up, so the next call tries again
	struct retro_video_views Empty;
	memset(&Empty, 0, sizeof(Empty));
	if (environ_cb == NULL || !environ_cb(RETRO_ENVIRONMENT_SET_VIDEO_VIEWS, &Empty))
		return;
	bViewsMapSent = false;

	// a map without images drops the ones the frontend held
	memset(ViewsHeld, 0, sizeof(ViewsHeld));
}

// the serial counter is kept: the frontend still holds the old images under their serials, and a
// new image must not reuse one of them. A rejection was for the old game's layers, and a romdata
// reload can bring another game
void VideoViewsForgetImages(void)
{
	memset(ViewsHeld, 0, sizeof(ViewsHeld));
	bViewsRejected = false;
}

void VideoViewsReset(void)
{
	memset(ViewsHeld, 0, sizeof(ViewsHeld));
	nViewsSerial = 0;
	nViewsStatus = 0;
	bViewsRejected = false;
	nViewsRejectedStatus = 0;
	bViewsMapSent = false;
	bViewsStatusUnknown = false;
}

void VideoViewsSubmit(INT32 nFrameWidth, INT32 nFrameHeight, float fViewAspect)
{
	BurnArtworkLayers Layers;
	float fX, fY, fW, fH;

	if (environ_cb == NULL || nFrameWidth <= 0 || nFrameHeight <= 0 || !BurnArtworkGetLayers(&Layers)) {
		VideoViewsClear();
		return;
	}

	// the layers can't be placed: send none, and take down any sent earlier
	if (!layers_placed(&Layers, &fX, &fY, &fW, &fH)) {
		VideoViewsClear();
		return;
	}

	struct retro_video_view View;
	memset(&View, 0, sizeof(View));
	View.width = nFrameWidth;
	View.height = nFrameHeight;
	View.screen = 0;
	View.eye = RETRO_VIDEO_VIEW_EYE_NONE;
	View.aspect_ratio = (fViewAspect >= 0.01f && fViewAspect <= 100.0f) ? fViewAspect : 0.0f;	// else the map is invalid

	struct retro_video_screen Screens[1 + VIEWS_LAYERS];
	struct retro_video_screen_image Images[VIEWS_LAYERS];
	ViewsHeldImage Sent[VIEWS_LAYERS];
	memset(Screens, 0, sizeof(Screens));
	memset(Images, 0, sizeof(Images));

	Screens[0].show = RETRO_VIDEO_SCREEN_SHOW_SHOWN;
	Screens[0].state = RETRO_VIDEO_SCREEN_STATE_ACTIVE;

	const UINT32 *pPixels[VIEWS_LAYERS] = { Layers.pUnder, Layers.pMul, Layers.pAdd };
	INT32 nBurnSerial[VIEWS_LAYERS] = { Layers.nSerialUnder, Layers.nSerialOver, Layers.nSerialOver };

	for (INT32 i = 0; i < VIEWS_LAYERS; i++) {
		struct retro_video_screen *pScreen = &Screens[1 + i];
		pScreen->name = ViewsLayers[i].szName;
		pScreen->flags = 0;			// not UPRIGHT: the stack turns with the game
		pScreen->state = RETRO_VIDEO_SCREEN_STATE_ACTIVE;
		pScreen->show = RETRO_VIDEO_SCREEN_SHOW_LAYER;
		pScreen->base = 0;
		pScreen->blend = ViewsLayers[i].nBlend;
		pScreen->z = 1 + i;
		pScreen->x = fX;
		pScreen->y = fY;
		pScreen->width = fW;
		pScreen->height = fH;
		pScreen->image = &Images[i];

		Images[i].width = Layers.nWidth;
		Images[i].height = Layers.nHeight;
		Images[i].pitch = (size_t)Layers.nPitch * sizeof(UINT32);
		Images[i].format = RETRO_PIXEL_FORMAT_XRGB8888;		// the layers' alpha is always 0xff

		const ViewsHeldImage *pHeld = &ViewsHeld[i];
		if (pHeld->bHeld && pHeld->nBurnSerial == nBurnSerial[i] && pHeld->nWidth == Layers.nWidth && pHeld->nHeight == Layers.nHeight) {
			Images[i].data = NULL;		// the frontend draws the image it holds
			Images[i].serial = pHeld->nSerial;
			Sent[i] = *pHeld;
		} else {
			Images[i].data = pPixels[i];
			Images[i].serial = next_serial();
			Sent[i].bHeld = true;
			Sent[i].nSerial = Images[i].serial;
			Sent[i].nBurnSerial = nBurnSerial[i];
			Sent[i].nWidth = Layers.nWidth;
			Sent[i].nHeight = Layers.nHeight;
		}
	}

	unsigned nLeftOut = 0;
	struct retro_video_views Views;
	memset(&Views, 0, sizeof(Views));
	Views.views = &View;
	Views.num_views = 1;
	Views.flags = RETRO_VIDEO_VIEWS_FLAG_SCREENS;
	Views.num_screens = 1 + VIEWS_LAYERS;
	Views.screens = Screens;
	Views.screens_left_out = &nLeftOut;

	// refused: the previous map, and the images it holds, stay in effect
	if (!environ_cb(RETRO_ENVIRONMENT_SET_VIDEO_VIEWS, &Views)) {
		views_reject("the frontend refused the artwork map", 0);
		return;
	}
	bViewsMapSent = true;

	// a screen left out took nothing from this map, the frontend keeps what it held for it
	for (INT32 i = 0; i < VIEWS_LAYERS; i++) {
		if ((nLeftOut & (1u << (1 + i))) == 0)
			ViewsHeld[i] = Sent[i];
	}

	// the frontend left out a screen (an image larger than it accepts, say): the artwork would be
	// drawn without that layer, so the core composites it instead
	if (nLeftOut)
		views_reject("the frontend left out artwork screens", nLeftOut);
}
