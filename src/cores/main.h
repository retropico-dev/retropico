//
// Created by cpasjuste on 02/08/23.
//

#ifndef RETROPICO_MAIN_H
#define RETROPICO_MAIN_H

#include "platform.h"
#include "../bootloader/bootloader.h"

#ifdef PICO_BUILD
#if defined(MB_NESPICO) || defined(MB_GBPICO) || defined(MB_SMSPICO) || defined(MB_MDPICO) || defined(MB_SNESPICO) || defined(MB_PCEPICO) || defined(MB_NGPPICO) || defined(MB_LYNXPICO) || defined(MB_CPSPICO) || defined(MB_TOKIPICO) || defined(MB_KONPICO) || defined(MB_S16PICO) || defined(MB_S18PICO)
// use direct drawing
#undef P2DDisplay
#define P2DDisplay PicoDisplayDirectDraw
#endif
#endif

#ifdef MB_NESPICO
#include "nespico.h"
#define MBCore NESPico
#elif MB_GBPICO
#include "gbpico.h"
#define MBCore GBPico
#elif MB_SMSPICO
#include "smspico.h"
#define MBCore SMSPico
#elif MB_MDPICO
#include "mdpico.h"
#define MBCore MDPico
#elif MB_SNESPICO
#include "snespico.h"
#define MBCore SNESPico
#elif MB_PCEPICO
#include "pcepico.h"
#define MBCore PCEPico
#elif MB_NGPPICO
#include "ngppico.h"
#define MBCore NGPPico
#elif MB_LYNXPICO
#include "lynxpico.h"
#define MBCore LynxPico
#elif defined(MB_CPSPICO) || defined(MB_CPS2PICO)
#include "cpspico.h"
#define MBCore CPSPico
#elif MB_TOKIPICO
#include "tokipico.h"
#define MBCore TOKIPico
#elif MB_KONPICO
#include "konpico.h"
#define MBCore KonPico
#elif MB_S16PICO
#include "s16pico.h"
#define MBCore S16Pico
#elif MB_S18PICO
#include "s18pico.h"
#define MBCore S18Pico
#elif MB_NEOPICO
#include "neopico.h"
#define MBCore NeoPico
#endif

#endif //RETROPICO_MAIN_H
