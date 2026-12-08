#include "AmpPlayer.h"

// A build without an amp player (see AmpPlayer.h).
namespace AmpPlayer
{
bool isAvailable()                                                         { return false; }
void registerType (te::Engine&)                                            {}
const char* getTypeName()                                                  { return ""; }
te::Plugin::Ptr create (te::Edit&)                                         { return {}; }
bool isAmp (const te::Plugin&)                                             { return false; }
void openBrowser (te::Edit&, te::Plugin*, std::function<te::Plugin*()>)    {}
void setDefaultAmpTrackMaker (std::function<te::Plugin*()>)                {}
void closeBrowser()                                                        {}
}
