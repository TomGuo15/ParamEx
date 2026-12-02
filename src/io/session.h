#pragma once
#include "core/json.h"
#include "core/model.h"

namespace px {
struct Settings : Geometry { Text extra,ciPath,ciSweep; };
struct Review : Override { Text source, sweep; Text extra; };
struct Source {
    Text path, sha256, family;
    Text extra;
    double lengthUm = missing;
};
struct Device {
    Text name;
    Settings geometry;
    Vector<Source> files;
    Vector<Review> overrides;
    Text extra;
    bool reviewed=false;
};
struct Substrate {
    Text name;
    Vector<Device> devices;
    Text extra;
};
struct Cohort {
    Text name;
    Settings geometry;
    Vector<Substrate> substrates;
    Text extra;
};
struct Session { Vector<Cohort> cohorts; Text extra; };
Session readSession(std::string_view text, Text& error);
using MapPath = Text (*)(const Text& path,const void* context, Text& error);
Text writeSession(const Session& session,Text& error,MapPath mapPath=nullptr,const void* context=nullptr);
Geometry inheritGeometry(const Geometry& cohort,const Geometry& device);
}
