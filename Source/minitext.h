/**
 * @file minitext.h
 *
 * Interface of scrolling dialog text.
 */
#pragma once

#include <string_view>

#include "engine.h"
#include "textdat.h"

namespace devilution {

/** Specify if the quest dialog window is being shown */
extern bool qtextflag;

/**
 * @brief Free the resouces used by the quest dialog window
 */
void FreeQuestText();

/**
 * @brief Load the resouces used by the quest dialog window, and initialize it's state
 */
void InitQuestText();

/**
 * @brief Start the given naration
 * @param m Index of narration from the Texts table
 */
void InitQTextMsg(_speech_id m);
#ifdef DEVILUTIONX_LIBRETRO
/**
 * @brief NelfePlay haven: a line of our own townspeople in the quest text
 * window, like InitQTextMsg (text already translated, its voice streamed;
 * without a voice the text scrolls at the pace of a spoken line).
 */
void InitQTextLine(std::string_view text, SfxID sfx);
/** NelfePlay (10/12) : le grand cadre dore du texte de quete, pour le recapitulatif d'expedition du havre. */
void DrawQTextBack(const Surface &out);
#endif

/**
 * @brief Draw the quest dialog window decoration and background.
 */
void DrawQTextBack(const Surface &out);

/**
 * @brief Draw the quest dialog window text.
 */
void DrawQText(const Surface &out);

} // namespace devilution
