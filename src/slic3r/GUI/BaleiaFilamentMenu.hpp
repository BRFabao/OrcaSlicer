#pragma once
#include <wx/file.h>
#include <wx/filefn.h>
#include <wx/utils.h>
#include <set>
#include <string>
#include <sstream>

namespace Slic3r { namespace GUI {
// One immutable Conn snapshot per menu. Never infer a Master from an inherited vendor.
class BaleiaFilamentMenu {
    bool restricted = false;
    std::set<std::string> entries;
public:
    explicit BaleiaFilamentMenu(bool filament = true) {
        wxString path;
        restricted = filament && wxGetEnv("STUDIO3D_MASTER_MENU", &path);
        if (!restricted || path.empty() || !wxFileExists(path)) return;
        wxFile input(path);
        wxString raw;
        if (!input.IsOpened() || input.Length() > 8388608 || !input.ReadAll(&raw, wxConvUTF8)) return;
        std::istringstream lines(raw.ToStdString(wxConvUTF8));
        std::string row;
        if (!std::getline(lines, row) || row != "studio3d.menu.v1") return;
        while (std::getline(lines, row)) entries.insert(row);
    }
    template<class P> bool accepts(const P& p) const {
        if (!restricted) return true;
        if (p.is_project_embedded) return false;
        if (p.is_system) return p.name.compare(0, 8, "Generic ") == 0;
        return entries.count(p.filament_id + "\t" + p.name) != 0;
    }
};
}}
