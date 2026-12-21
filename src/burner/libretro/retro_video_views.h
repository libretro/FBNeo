#ifndef __RETRO_VIDEO_VIEWS__
#define __RETRO_VIDEO_VIEWS__

// Layered artwork through RETRO_ENVIRONMENT_SET_VIDEO_VIEWS: the layers of BurnArtworkGetLayers()
// are LAYER screens over the game, so shaders only touch the game image. Needs retro_common.h
// first. VideoViewsWantLayered(), VideoViewsSubmit() and VideoViewsClear() call the frontend:
// only from retro_load_game() or retro_run().

bool VideoViewsWantLayered(void);		// asks the frontend's status (each retro_run): can it draw the layers?
bool VideoViewsLayersFit(void);			// after BurnArtworkSetLayered(1), before sizing for it: false rejects layered mode
void VideoViewsSubmit(INT32 nFrameWidth, INT32 nFrameHeight, float fViewAspect);	// this frame's map, before video_cb
void VideoViewsClear(void);				// the core composites the artwork: takes down a map it sent
void VideoViewsForgetImages(void);		// retro_reset() reloads the game: the next map re-sends every layer, a rejection is dropped
void VideoViewsReset(void);				// forgets everything, at unload (the frontend clears its map itself)

// the game screen's display aspect, from the layout's (BurnDrvGetAspect() while layered)
float VideoViewsGameAspect(const BurnArtworkLayers *pLayers, INT32 nAspectX, INT32 nAspectY, bool bVertical);

#endif
