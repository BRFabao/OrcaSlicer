// The QA launcher supplies an ACL-restricted session descriptor. No SQL or cloud access.
namespace baleia_qa {
using Json = nlohmann::json;
Json exchange_master(const wxString& path, Json request)
{
    wxFile file(path);
    wxString raw;
    if (!file.IsOpened() || file.Length() > 4096 || !file.ReadAll(&raw)) throw std::runtime_error("session");
    auto session = Json::parse(into_u8(raw));
    int port = session.at("port").get<int>();
    std::string encoded = session.at("key").get<std::string>();
    unsigned char secret[36]{};
    if (port < 1024 || port > 65535 || encoded.size() != 44 || encoded.back() != '=' ||
        EVP_DecodeBlock(secret, reinterpret_cast<const unsigned char*>(encoded.data()), 44) != 33)
        throw std::runtime_error("session");
    request["schema"] = "baleia.qa.1";
    auto body = request.dump();
    if (body.size() > 16384) throw std::runtime_error("size");
    boost::asio::ip::tcp::iostream stream;
    stream.expires_after(std::chrono::seconds(request.value("action",std::string())=="measure33" || request.value("action",std::string())=="master33" || request.value("action",std::string())=="register" ? 60 : 4));
    stream.connect("127.0.0.1", std::to_string(port));
    auto read_exact = [&](size_t n) {
        std::string data(n, '\0');
        if (!stream.read(&data[0], n)) throw std::runtime_error("read");
        return data;
    };
    const auto nonce = read_exact(32);
    auto sign = [&](char tag, const std::string& msg) {
        auto payload = tag + nonce + msg;
        unsigned char mac[EVP_MAX_MD_SIZE];
        unsigned int len = 0;
        if (!HMAC(EVP_sha256(), secret, 32, reinterpret_cast<const unsigned char*>(payload.data()), payload.size(), mac, &len) || len != 32)
            throw std::runtime_error("mac");
        return std::string(reinterpret_cast<char*>(mac), len);
    };
    auto sig = sign(1,body);
    for (int shift = 24; shift >= 0; shift -= 8) stream.put(static_cast<char>((body.size() >> shift) & 255));
    stream.write(sig.data(),32).write(body.data(),body.size()).flush();
    uint32_t size = 0;
    for (unsigned char ch : read_exact(4)) size = (size << 8) | ch;
    if (size == 0 || size > 1048576) throw std::runtime_error("size");
    auto tag = read_exact(32);
    auto reply = read_exact(size);
    if (CRYPTO_memcmp(tag.data(),sign(2,reply).data(),32)) throw std::runtime_error("response");
    return Json::parse(reply);
}

// Cache only the provenance flag, never infer a calibration from the generic K=0.02.
static std::string master_k_key(const std::string& id, const std::string& preset)
{
    return calculate_md5(id + "|" + preset);
}

void remember_master_k(const std::string& id, const std::string& preset, const Json& fields)
{
    auto* cfg = wxGetApp().app_config;
    if (!cfg || !fields.is_object()) return;
    const auto key = master_k_key(id, preset);
    const bool confirmed = fields.contains("pressure_advance") &&
        fields.at("pressure_advance").is_string() && !fields.at("pressure_advance").get<std::string>().empty();
    if ((cfg->get("baleia_master_k", key) == "yes") != confirmed)
        cfg->set("baleia_master_k", key, confirmed ? "yes" : "no");
}

void observe_master_k(const std::string& source_id, const std::string& preset, const Json& fields)
{
    remember_master_k("P" + calculate_md5(source_id).substr(0,7), preset, fields);
}

bool has_master_k(const std::string& id, const std::string& preset)
{
    auto* cfg = wxGetApp().app_config;
    return cfg && cfg->get("baleia_master_k", master_k_key(id, preset)) == "yes";
}

// Only apply measured fields to the Conn-owned preset for this exact nozzle.
static bool apply_measured(Preset& preset, const Json& fields)
{
    for (auto it = fields.begin(); it != fields.end(); ++it) {
        const auto& k = it.key();
        if (k != "pressure_advance" && k != "filament_flow_ratio" && k != "filament_max_volumetric_speed" &&
            k != "nozzle_temperature" && k != "nozzle_temperature_initial_layer") return false;
        auto* opt = preset.config.option(k, true);
        if (!opt || !opt->deserialize(it.value().get<std::string>())) return false;
        if (k == "pressure_advance") {
            auto* enabled = preset.config.option("enable_pressure_advance", true);
            if (!enabled || !enabled->deserialize("1")) return false;
        }
    }
    return true;
}

bool update_master_profile(const Json& item)
{
    auto& collection = wxGetApp().preset_bundle->filaments;
    const auto name = item.at("name").get<std::string>() + " @" + item.at("printer").get<std::string>();
    auto* saved = collection.find_preset(name, false, true);
    if (!saved || !saved->is_user() || saved->name != name || saved->file.empty() ||
        saved->filament_id != "P" + calculate_md5(item.at("id").get<std::string>()).substr(0,7)) return false;
    const bool current = collection.get_selected_preset().name == name;
    // Save only the confirmed fields over the clean preset, never the tower overrides.
    const bool dirty = current && collection.current_is_dirty();
    Preset candidate(*saved);
    if (!apply_measured(candidate, item.at("confirmed"))) return false;
    remember_master_k(saved->filament_id, name, item.at("confirmed"));
    auto changed = candidate.config.diff(saved->config);
    const bool save_needed = !changed.empty();
    if (dirty && item.at("confirmed").contains("pressure_advance")) {
        changed.push_back("pressure_advance");
        changed.push_back("enable_pressure_advance");
    }
    const auto* parent = collection.get_preset_parent(*saved);
    DynamicPrintConfig baseline;
    if (parent) baseline = parent->config;
    if (save_needed && !candidate.save(parent ? &baseline : nullptr)) return false;
    saved->config = candidate.config;
    if (current) {
        if (dirty) collection.get_edited_preset().config.apply_only(candidate.config, changed);
        else collection.get_edited_preset().config = candidate.config;
        collection.update_dirty();
    }
    return true;
}

static bool install_profiles(const Json& m)
{
    auto* bundle = wxGetApp().preset_bundle;
    auto& presets = bundle->filaments;
    const auto name = m.at("name").get<std::string>();
    const auto id = "P" + calculate_md5(m.at("id").get<std::string>()).substr(0,7);
    const auto hex = m.at("hex").get<std::string>();
    const auto type = m.at("material").get<std::string>();
    const auto vendor = m.at("vendor").get<std::string>();
    std::vector<std::pair<std::string,std::string>> jobs;
    for (const auto& other : presets.get_presets())
        if (other.filament_id == id && other.name.find(name + " @") != 0) return false;
    for (const auto& item : m.at("profiles")) {
        const auto printer = item.at("printer").get<std::string>();
        const auto source = item.at("source").get<std::string>();
        if (item.at("variant") != "Direct Drive Standard") continue;
        if (!bundle->printers.find_preset(printer)) continue;
        remember_master_k(id, name + " @" + printer, item.value("confirmed", Json::object()));
        if (auto* old = presets.find_preset(name + " @" + printer)) {
            if (old->filament_id != id || old->is_system) return false;
            if (item.contains("confirmed") && !item.at("confirmed").empty()) {
                Json row = item;
                row["id"] = m.at("id");
                row["name"] = name;
                if (!update_master_profile(row)) return false;
            }
            continue;
        }
        auto* base = presets.find_preset(source);
        if (!base || !base->is_system || source.find("Generic " + type + " @") != 0) return false;
        jobs.emplace_back(printer,source);
    }
    for (const auto& job : jobs) {
        const auto& printer = job.first;
        Preset base(*presets.find_preset(job.second));
        base.config.set_key_value("default_filament_colour", new ConfigOptionStrings({hex}));
        for (const auto& profile : m.at("profiles")) {
            if (profile.at("printer") != printer || profile.at("variant") != "Direct Drive Standard" ||
                !profile.contains("confirmed")) continue;
            if (!apply_measured(base,profile.at("confirmed"))) return false;
        }
        DynamicConfig config;
        config.set_key_value("filament_vendor", new ConfigOptionStrings({vendor}));
        config.set_key_value("filament_type", new ConfigOptionStrings({type}));
        config.set_key_value("compatible_printers", new ConfigOptionStrings({printer}));
        std::vector<std::string> failures;
        if (!presets.clone_presets_for_filament(&base, failures, name, id, config, printer, false)) return false;
    }
    bundle->update_compatible(PresetSelectCompatibleType::Always);
    if (m.contains("restore_id")) return true;
    return presets.find_preset(name + " @" + bundle->printers.get_edited_preset().name) != nullptr;
}

// Only the Conn can schedule a local restore. Reuse its current Master on the next entry.
void restore_pending_filaments()
{
    wxString session;
    if (!wxGetEnv("STUDIO3D_BALEIA_QA_SESSION", &session) || session.empty() ||
        !wxFileExists(session + ".restore") || !wxGetApp().mainframe || !wxGetApp().preset_bundle)
        return;
    static bool busy = false;
    if (busy) return;
    busy = true;
    try {
        auto response = exchange_master(session, {{"action","restore_pending"}});
        if (response.at("ok").get<bool>()) {
            bool changed = false;
            for (const auto& item : response.at("items")) {
                if (!install_profiles(item)) continue;
                changed = true;
                exchange_master(session, {{"action","restore_done"},{"id",item.at("restore_id")}});
            }
            if (changed) wxGetApp().sidebar().update_all_preset_comboboxes();
        }
    } catch (const std::exception&) {
        BOOST_LOG_TRIVIAL(warning) << "Baleia QA: local filament restoration pending";
    }
    busy = false;
}

static void build_dialog(wxDialog* dlg, const wxString& path)
{
    dlg->SetTitle(wxString::FromUTF8("Criar filamento"));
    auto* outer = new wxBoxSizer(wxVERTICAL);
    auto* form = new wxFlexGridSizer(2,dlg->FromDIP(10),dlg->FromDIP(14));
    form->AddGrowableCol(1);
    auto field = [&](const char* label,wxWindow* widget) {
        form->Add(new wxStaticText(dlg,wxID_ANY,wxString::FromUTF8(label)),0,wxALIGN_CENTER_VERTICAL);
        form->Add(widget,1,wxEXPAND);
    };
    auto* vendor = new ::wxComboBox(dlg,wxID_ANY);
    vendor->SetMinSize(dlg->FromDIP(wxSize(270,32)));
    field("Fabricante",vendor);
    auto* material = new wxChoice(dlg,wxID_ANY);
    material->Append("PLA"); material->Append("PETG"); material->SetSelection(0);
    field("Material",material);
    auto* series = new ::wxComboBox(dlg,wxID_ANY);
    for (auto s : {"Básico","Silk","Mármore","Fosco"}) series->Append(wxString::FromUTF8(s));
    series->SetSelection(0);
    field("Série ou acabamento",series);
    auto* color = new wxTextCtrl(dlg,wxID_ANY);
    field("Nome da cor",color);
    auto* picker = new wxColourPickerCtrl(dlg,wxID_ANY,wxColour(34,159,140));
    field("Cor",picker);
    auto* hex = new wxTextCtrl(dlg,wxID_ANY,"#229F8C");
    hex->SetMaxLength(7);
    field("Código HEX",hex);
    auto* preview = new wxStaticText(dlg,wxID_ANY,wxEmptyString,wxDefaultPosition,dlg->FromDIP(wxSize(465,53)),wxST_NO_AUTORESIZE);
    auto* status = new wxStaticText(dlg,wxID_ANY,wxString::FromUTF8("O perfil herda a base genérica. Registre os testes em Calibração → Master de filamentos."),wxDefaultPosition,dlg->FromDIP(wxSize(465,58)),wxST_NO_AUTORESIZE);
    auto* save = new wxButton(dlg,wxID_OK,wxString::FromUTF8("Cadastrar filamento"));
    auto* buttons = new wxBoxSizer(wxHORIZONTAL);
    buttons->AddStretchSpacer();
    buttons->Add(new wxButton(dlg,wxID_CANCEL,wxString::FromUTF8("Cancelar")),0,wxRIGHT,dlg->FromDIP(8));
    buttons->Add(save);
    outer->Add(form,0,wxALL|wxEXPAND,dlg->FromDIP(18));
    for (auto* line : {preview,status}) outer->Add(line,0,wxLEFT|wxRIGHT|wxEXPAND,dlg->FromDIP(18));
    outer->Add(buttons,0,wxALL|wxEXPAND,dlg->FromDIP(15));
    dlg->SetSizerAndFit(outer);
    dlg->CentreOnParent();
    auto show = [=](const wxString& msg){status->SetLabelText(msg);status->Wrap(dlg->FromDIP(460));};
    auto trim = [](wxString v){v.Trim(true);v.Trim(false);return v;};
    auto refresh = [=](){
        wxString v=trim(vendor->GetValue()), s=trim(series->GetValue()), c=trim(color->GetValue());
        auto h=hex->GetValue().Upper();
        bool valid=h.size()==7 && h[0]=='#' && h.Mid(1).find_first_not_of("0123456789ABCDEF")==wxString::npos;
        if(valid) picker->SetColour(wxColour(h));
        save->Enable(valid && !v.empty() && !s.empty() && !c.empty());
        preview->SetLabelText(v+" "+material->GetStringSelection()+" "+s+" - "+c);
        preview->Wrap(dlg->FromDIP(460));
    };
    dlg->Bind(wxEVT_TEXT,[=](wxCommandEvent& e){refresh();e.Skip();});
    material->Bind(wxEVT_CHOICE,[=](wxCommandEvent&){refresh();});
    picker->Bind(wxEVT_COLOURPICKER_CHANGED,[=](wxColourPickerEvent& e){hex->ChangeValue(e.GetColour().GetAsString(wxC2S_HTML_SYNTAX));refresh();});
    try {
        auto r=exchange_master(path,{{"action","vendors"}});
        for (const auto& v:r.at("vendors")) vendor->Append(from_u8(v.get<std::string>()));
    } catch (...) {show(wxString::FromUTF8("Confira a conexão local com o Conn."));}
    save->Bind(wxEVT_BUTTON,[=](wxCommandEvent&){
        save->Disable();
        try {
            auto r=exchange_master(path,{{"action","register"},{"vendor",into_u8(trim(vendor->GetValue()))},
              {"material",into_u8(material->GetStringSelection())},{"series",into_u8(trim(series->GetValue()))},
              {"color",into_u8(trim(color->GetValue()))},{"hex",into_u8(hex->GetValue().Upper())}});
            if (!r.value("ok",false)) show(from_u8(r.value("message",std::string("Confira os campos."))));
            else if (!install_profiles(r)) show(wxString::FromUTF8("Salvo no Conn. Falta uma base compatível ou há conflito local. Confira o perfil e tente novamente."));
            else { dlg->EndModal(wxID_OK); return; }
        } catch (...) {show(wxString::FromUTF8("Não foi possível confirmar o perfil. Verifique o Conn e tente novamente."));}
        refresh();
    });
    refresh();
}
} // namespace baleia_qa
