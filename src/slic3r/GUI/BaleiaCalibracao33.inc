// Included in Slic3r::GUI::baleia_qa in MainFrame.cpp.
bool update_master_profile(const nlohmann::json&);
void observe_master_k(const std::string&, const std::string&, const nlohmann::json&);
static bool master33_enabled()
{
    wxString flag;
    return wxGetEnv("STUDIO3D_MASTER33",&flag) && flag=="1";
}

static void show_master33(MainFrame* owner)
{
    using Row = nlohmann::json;
    wxString path;
    if (!wxGetEnv("STUDIO3D_BALEIA_QA_SESSION",&path) || path.empty()) return;
    auto tr=[](const char* s){return wxString::FromUTF8(s);};
    auto* bundle=wxGetApp().preset_bundle;
    const std::string printer=bundle->printers.get_edited_preset().name;
    const auto first=[&]() -> std::string {
        return bundle->filament_presets.empty()?std::string():bundle->filament_presets[0];
    };
    auto request=[&](Row payload){
        wxDialog wait(owner,wxID_ANY,tr("Master de filamentos"),wxDefaultPosition,wxDefaultSize,wxCAPTION);
        auto* box=new wxBoxSizer(wxVERTICAL);
        box->Add(new wxStaticText(&wait,wxID_ANY,tr("Sincronizando com a Central…")),0,wxALL,wait.FromDIP(24));
        wait.SetSizerAndFit(box);
        wait.CentreOnParent();
        auto future=std::async(std::launch::async,[path,payload](){return exchange_master(path,payload);});
        wxTimer timer(&wait);
        wait.SetEscapeId(wxID_NONE);
        wait.Bind(wxEVT_TIMER,[&](wxTimerEvent&){
            if (future.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
                timer.Stop();
                wait.EndModal(wxID_OK);
            }
        },timer.GetId());
        timer.Start(80);
        wait.ShowModal();
        Row r=future.get();
        if (!r.value("ok",false)) {
            wxMessageBox(from_u8(r.value("message",std::string("Confira a conexão com o Conn."))),tr("Master"),wxOK|wxICON_WARNING,owner);
            return Row();
        }
        return r;
    };
    try {
        for (;;) {
            Row result=request({{"action","master33"},{"printer",printer}});
            if (result.is_null()) return;
            auto& items=result.at("items");
            bool refreshed_k = false;
            for (const auto& row : items) {
                const auto name = row.at("name").get<std::string>() + " @" + printer;
                observe_master_k(row.at("id").get<std::string>(),
                                 name, row.at("confirmed"));
                // Older QA builds could leave a confirmed K pending after a test.
                if (first() == name && row.at("confirmed").contains("pressure_advance")) {
                    Row sync = row;
                    sync["printer"] = printer;
                    sync["confirmed"] = Row{{"pressure_advance", row.at("confirmed").at("pressure_advance")}};
                    refreshed_k = update_master_profile(sync);
                }
            }
            if (refreshed_k) {
                owner->update_filament_tab_ui();
                wxGetApp().sidebar().update_all_preset_comboboxes();
                wxGetApp().plater()->on_config_change(bundle->full_config());
            }
            wxDialog dlg(owner,wxID_ANY,tr("Master de filamentos"));
            auto* layout=new wxBoxSizer(wxVERTICAL);
            int gap=dlg.FromDIP(12);
            auto label=[&](const wxString& s){return new wxStaticText(&dlg,wxID_ANY,s);};
            layout->Add(label(from_u8(printer)+tr("    •    Central   r")+from_u8(result.at("revision").get<std::string>())),0,wxALL,gap);
            auto* choose=new wxChoice(&dlg,wxID_ANY);
            choose->SetMinSize(dlg.FromDIP(wxSize(440,32)));
            int selected=wxNOT_FOUND;
            for (const auto& row:items) {
                std::string name=row.at("name").get<std::string>();
                int index=choose->Append(from_u8(std::to_string(row.at("count").get<int>())+"/4    "+name));
                if (name+" @"+printer==first()) selected=index;
            }
            if (selected==wxNOT_FOUND && items.size()==1) selected=0;
            if (selected!=wxNOT_FOUND) choose->SetSelection(selected);
            auto* top=new wxBoxSizer(wxHORIZONTAL);
            top->Add(choose,1,wxEXPAND);
            auto* create=new wxButton(&dlg,wxID_ANY,tr("+ Novo filamento"));
            top->Add(create,0,wxLEFT,gap);
            layout->Add(top,0,wxEXPAND|wxLEFT|wxRIGHT,gap);
            auto* hint=label(wxEmptyString);
            hint->SetMinSize(dlg.FromDIP(wxSize(590,44)));
            layout->Add(hint,0,wxALL|wxEXPAND,gap);
            const char* keys[]={"nozzle_temperature","filament_flow_ratio","pressure_advance","filament_max_volumetric_speed","nozzle_temperature_initial_layer"};
            const char* titles[]={"Temperatura (°C)","Fluxo (razão)","Fator K","Vazão máxima (mm³/s)","1ª camada (opcional)"};
            const CalibKind tests[]={CalibKind::Temperature,CalibKind::FlowRatio,CalibKind::PressureAdvance,CalibKind::MaxVolumetric};
            auto* grid=new wxFlexGridSizer(6,gap,gap);
            grid->AddGrowableCol(0);
            for (auto heading:{"Parâmetro","Original","Registrado","Em uso","Medição","Teste do Orca"}) grid->Add(label(tr(heading)));
            wxStaticText* current[5]{};
            wxStaticText* original[5]{};
            wxStaticText* local[5]{};
            wxTextCtrl* values[5]{};
            wxButton* test[4]{};
            int next=-1;
            for (int i=0;i<5;++i) {
                grid->Add(label(tr(titles[i])),0,wxALIGN_CENTER_VERTICAL);
                original[i]=label(tr("—"));
                original[i]->SetMinSize(dlg.FromDIP(wxSize(78,24)));
                grid->Add(original[i],0,wxALIGN_CENTER_VERTICAL);
                current[i]=label(tr("Pendente"));
                current[i]->SetMinSize(dlg.FromDIP(wxSize(92,24)));
                grid->Add(current[i],0,wxALIGN_CENTER_VERTICAL);
                local[i]=label(tr("—"));
                local[i]->SetMinSize(dlg.FromDIP(wxSize(78,24)));
                grid->Add(local[i],0,wxALIGN_CENTER_VERTICAL);
                values[i]=new wxTextCtrl(&dlg,wxID_ANY,wxEmptyString,wxDefaultPosition,dlg.FromDIP(wxSize(85,30)));
                values[i]->SetMaxLength(18);
                grid->Add(values[i]);
                if (i==4) {grid->Add(label(tr("Herda do bico")),0,wxALIGN_CENTER_VERTICAL);continue;}
                test[i]=new wxButton(&dlg,wxID_ANY,tr("Calibrar"));
                grid->Add(test[i],0,wxEXPAND);
                test[i]->Bind(wxEVT_BUTTON,[&,i](wxCommandEvent&){
                    for (auto* input:values) if (!input->IsEmpty()) {
                        wxMessageBox(tr("Grave ou limpe as medições antes de abrir outro teste."),tr("Master"),wxOK,&dlg);return;
                    }
                    next=i;dlg.EndModal(wxID_OK);
                });
            }
            layout->Add(grid,0,wxLEFT|wxRIGHT|wxEXPAND,gap);
            auto* defaults=label(wxEmptyString);
            defaults->SetMinSize(dlg.FromDIP(wxSize(600,56)));
            layout->Add(defaults,0,wxALL|wxEXPAND,gap);
            auto* footer=new wxBoxSizer(wxHORIZONTAL);
            auto* save=new wxButton(&dlg,wxID_ANY,tr("Revisar e enviar ao Conn"));
            footer->AddStretchSpacer();
            footer->Add(new wxButton(&dlg,wxID_CANCEL,tr("Fechar")),0,wxRIGHT,gap);
            footer->Add(save);
            layout->Add(footer,0,wxALL|wxEXPAND,gap);
            auto refresh=[&](){
                selected=choose->GetSelection();
                bool valid=selected!=wxNOT_FOUND;
                Row row=valid?items.at(selected):Row::object();
                bool ready=valid && first()==row.at("name").get<std::string>()+" @"+printer;
                bool write=valid && result.at("writable").get<bool>();
                hint->SetLabelText(tr(items.empty()?"Cadastre um PLA ou PETG ou selecione um perfil A1 / A1 mini em Preparar.":
                    !valid?"Escolha um filamento para consultar as medições.":
                    !write?"Somente leitura. Consulte a permissão de publicação no Conn.":
                    !ready?"Para abrir um teste, selecione este perfil como filamento 1 em Preparar.":
                    "Envie só medições. Passe o mouse em Registrado para ver conta e data.\nEm uso inclui ajustes temporários do teste."));
                for (int i=0;i<5;++i){
                    auto display = [&](const Preset* p) -> wxString {
                        if (!p) return tr("—");
                        if (i==2) {
                            const auto* pa=p->config.option("enable_pressure_advance");
                            if (!pa || pa->serialize().substr(0,1)!="1") return tr("Off");
                        }
                        const auto* opt=p->config.option(keys[i]);
                        if (!opt) return tr("—");
                        auto raw=opt->serialize();
                        return from_u8(raw.substr(0,raw.find(',')));
                    };
                    const auto* source=valid ? bundle->filaments.find_preset(row.value("source",std::string()),false,true) : nullptr;
                    const auto* active=ready ? bundle->filaments.find_preset(first(),false,false) : nullptr;
                    original[i]->SetLabelText(display(source));
                    local[i]->SetLabelText(display(active));
                    bool known=valid && row.at("confirmed").contains(keys[i]);
                    current[i]->SetLabelText(known?from_u8(row.at("confirmed").at(keys[i]).get<std::string>()):tr(i==4?"Automática":"Pendente"));
                    current[i]->SetForegroundColour(known?wxColour(18,166,118):wxColour(201,130,43));
                    wxString audit=tr("Sem medição registrada.");
                    if (known) {
                        auto by=row.value("confirmedBy",Row::object());
                        auto when=row.value("confirmedAt",Row::object());
                        audit=tr("Conta: ")+from_u8(by.value(keys[i],std::string("—")))+
                              tr("\nData (UTC): ")+from_u8(when.value(keys[i],std::string("—")));
                    }
                    current[i]->SetToolTip(audit);
                    values[i]->ChangeValue(wxEmptyString);
                    values[i]->Enable(write);
                    if(i<4)test[i]->Enable(ready);
                }
                save->Enable(write);
                wxString details;
                if(valid){
                    const auto& base=row.at("inherited");
                    details=tr("Base genérica    •    PEI texturizada: ")+from_u8(base.value("textured_plate_temp",std::string("—")))+
                        tr(" °C    •    Mínimo na torre: ")+from_u8(base.value("filament_minimal_purge_on_wipe_tower",std::string("—")))+
                        tr(" mm³\nPurga herdada da base. A primeira camada acompanha o bico até ser personalizada.");
                }
                defaults->SetLabelText(details);
            };
            choose->Bind(wxEVT_CHOICE,[&](wxCommandEvent&){
                for(auto* input:values)if(!input->IsEmpty()){
                    if(wxMessageBox(tr("Descartar medições não enviadas?"),tr("Master"),wxYES_NO|wxNO_DEFAULT,&dlg)!=wxYES){choose->SetSelection(selected);return;}
                    break;
                }
                refresh();
            });
            create->Bind(wxEVT_BUTTON,[&](wxCommandEvent&){
                for(auto* input:values)if(!input->IsEmpty()){
                    if(wxMessageBox(tr("Descartar medições não enviadas?"),tr("Master"),wxYES_NO|wxNO_DEFAULT,&dlg)!=wxYES)return;
                    break;
                }
                next=5;dlg.EndModal(wxID_OK);
            });
            create->Enable(result.at("writable").get<bool>());
            Row edits=Row::object();
            save->Bind(wxEVT_BUTTON,[&](wxCommandEvent&){
                edits=Row::object();
                wxString review=choose->GetStringSelection()+"\n"+from_u8(printer)+"\n";
                for(int i=0;i<5;++i){
                    wxString v=values[i]->GetValue();v.Trim().Trim(false);v.Replace(",",".");
                    if (v.empty())continue;
                    edits[keys[i]]=into_u8(v);
                    review+="\n"+tr(titles[i])+"   "+current[i]->GetLabel()+tr(" → ")+v;
                }
                if (edits.empty()){wxMessageBox(tr("Informe uma medição."),tr("Master"),wxOK,&dlg);return;}
                if(edits.contains(keys[0]) && !edits.contains(keys[4])) {
                    const auto& old=items.at(selected).at("confirmed");
                    if(!old.contains(keys[4]) || (old.contains(keys[0]) && old.at(keys[0])==old.at(keys[4])))
                        review+=tr("\n1ª camada acompanha a temperatura do bico.");
                }
                if(edits.contains(keys[2]))review+=tr("\nO perfil vai ativar o fator K.");
                if(wxMessageBox(review,tr("Gravar na Central e atualizar o perfil?"),wxYES_NO|wxNO_DEFAULT,&dlg)==wxYES){
                    next=4;dlg.EndModal(wxID_OK);
                }
            });
            refresh();
            dlg.SetSizerAndFit(layout);dlg.CentreOnParent();
            if(dlg.ShowModal()!=wxID_OK || next<0)return;
            if(next==5){
                CreateFilamentPresetDialog add(owner);
                if(add.ShowModal()==wxID_OK){
                    owner->update_side_preset_ui();
                    wxGetApp().sidebar().update_all_preset_comboboxes();
                }
                continue;
            }
            if(next<4){owner->run_calibration(tests[next]);return;}
            const auto id=items.at(selected).at("id").get<std::string>();
            Row receipt=request({{"action","measure33"},{"printer",printer},{"id",id},{"revision",result.at("revision")},{"edits",edits}});
            if(receipt.is_null())continue;
            bool applied=false;
            for(const auto& row:receipt.at("items"))if(row.at("id")==id)applied=update_master_profile(row);
            if(applied){
                owner->update_filament_tab_ui();
                wxGetApp().sidebar().update_all_preset_comboboxes();
                wxGetApp().plater()->on_config_change(bundle->full_config());
            }
            wxMessageBox(tr("Central r")+from_u8(receipt.at("revision").get<std::string>())+
                tr(applied?" • Perfil atualizado. Confira o fatiamento.":" • Salvo. Perfil local pendente. Confira o perfil e sincronize antes de imprimir."),
                tr("Master"),wxOK|wxICON_INFORMATION,owner);
        }
    } catch(const std::exception&){
        wxMessageBox(tr("Não foi possível confirmar a operação. Confira o Conn e reabra o painel antes de repetir."),tr("Master"),wxOK|wxICON_WARNING,owner);
    }
}
