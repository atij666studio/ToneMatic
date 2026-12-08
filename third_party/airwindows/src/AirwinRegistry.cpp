/*
 * AirwinConsolidated - an adaptation of the airwindows effect suite
 * for various open source clients
 *
 * This source released under the MIT License, found in ~/LICENSE.md.
 *
 * Copyright 2023 by the authors as described in the github transaction log
 *
 * Tonematic: the upstream file also loads per-effect documentation through
 * cmrc; Tonematic reads those .txt files from disk instead (see
 * src/AirwindowsPlugin.cpp), so this copy keeps only the registry itself.
 */

#include "AirwinRegistry.h"

std::vector<AirwinRegistry::awReg> AirwinRegistry::registry;
std::set<std::string> AirwinRegistry::categories;
std::vector<int> AirwinRegistry::fxAlphaOrdering;
std::vector<int> AirwinRegistry::fxChrisOrdering;
std::map<std::string, std::vector<std::string>> AirwinRegistry::fxByCategory;
std::map<std::string, std::vector<std::string>> AirwinRegistry::fxByCategoryChrisOrder;
std::unordered_map<std::string, int> AirwinRegistry::nameToIndex;
std::map<std::string, std::unordered_set<std::string>> AirwinRegistry::namesByCollection;

std::string AirwinRegistry::documentationStringFor (int) { return {}; }
void AirwinRegistry::dumpStatsToStdout() {}

#include "ModuleAdd.h" // registers every effect, then completes the registry
