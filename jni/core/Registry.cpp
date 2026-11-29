// Module factory. Each module .cpp defines its make function; until it exists the weak stub returns null
// and the engine simply has no module at that id.
#include "Module.h"

namespace tf
{
#define WEAK_MAKER(fn) __attribute__((weak)) Module* fn() { return nullptr; }
WEAK_MAKER(makePartials)
WEAK_MAKER(makeGrainfield)
WEAK_MAKER(makeTantri)
WEAK_MAKER(makeOneiro)
WEAK_MAKER(makeSoundgrain)
WEAK_MAKER(makeKit)
WEAK_MAKER(makeSpreek)
WEAK_MAKER(makeConvo)
WEAK_MAKER(makeOpenproc)
WEAK_MAKER(makeCassetter)
WEAK_MAKER(makeNeuro)
WEAK_MAKER(makeObliq)
WEAK_MAKER(makeSeaflake)
WEAK_MAKER(makeGame)

Module* createModule(int id)
{
    switch (id)
    {
        case M_PARTIALS: return makePartials();
        case M_GRAINFIELD: return makeGrainfield();
        case M_TANTRI: return makeTantri();
        case M_ONEIRO: return makeOneiro();
        case M_SONDU: return makeSoundgrain(); // SoundGrain, stereo (the 3-D Sondugrande is not on the tablet)
        case M_KIT: return makeKit(); // faltung kt1 drum machine
        case M_SPREEK: return makeSpreek(); // spreekbuis
        case M_CONVO: return makeConvo();
        case M_OPENPROC: return makeOpenproc();
        case M_CASSETTER: return makeCassetter();
        case M_NEURO: return makeNeuro();
        case M_OBLIQ: return makeObliq();
        case M_SEAFLAKE: return makeSeaflake();
        case M_GAME: return makeGame(); // slot 12 = Balloon Shop (stereo port of the user's plug-in)
        default: return nullptr;
    }
}
}
