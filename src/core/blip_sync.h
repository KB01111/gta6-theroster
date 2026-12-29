#pragma once

#include "core/streamer.h"

namespace shellco {

using DesiredMarkers = std::map<std::string, Marker>;
DesiredMarkers desired_markers(const CompanyState&, const Catalog&, const Streamer&);

class BlipSync {
public:
    void reconcile(const DesiredMarkers&, IGameBackend&);
    bool clear(IGameBackend&);

private:
    struct Entry { MarkerHandle handle; Marker marker; };
    std::map<std::string, Entry> active_;
};

}
