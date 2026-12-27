#include "native_controls.h"
#include <cmath>
#include <cstdio>
extern "C" __declspec(dllexport) int CFControls(unsigned i,CFControl82* row,int op) {
    namespace s=renodx::utils::settings;
    if(!s::settings||!row||i>=s::settings->size())return 0;
    auto* item=(*s::settings)[i];
    if(!item||!item->HasNumericValue()||item->key.empty()||!item->is_visible())return -1;
    const auto& key=item->key;
    float hi=item->GetMax(),lo=item->min;
    if(!(hi>lo)||!std::isfinite(lo)||!std::isfinite(hi))return -1;
    bool scaled=hi==100 && item->default_value==50 && (key=="ColorGradeContrast"||key=="ColorGradeSaturation"||key=="ColorGradeShadows"||key=="ColorGradeHighlights");
    const float scale=scaled?50.f:1.f;
    if(op){
        if(!item->is_enabled()||s::preset_index==0||!std::isfinite(row->value)||(op==2&&!item->can_reset))return -1;
        float val=op==2?item->default_value:row->value*scale;
        auto prev=item->GetValue();
        if(item->value_type!=s::SettingValueType::FLOAT)val=std::round(val);
        item->Set(std::clamp(val,lo,hi));
        item->on_change();
        {
            const std::unique_lock lock(renodx::utils::mutex::global_mutex);
            item->Write();
            item->on_change_value(prev,item->GetValue());
        }
        item->WriteToConfig(item->is_global?s::global_name:s::GetCurrentPresetName());
    }
    row->value=item->GetValue()/scale;
    if(op)return 1;
    row->lo=lo/scale;row->hi=hi/scale;row->initial=item->default_value/scale;
    row->reset=item->can_reset;
    row->enabled=item->is_enabled()&&s::preset_index!=0;
    row->kind=item->value_type==s::SettingValueType::BOOLEAN?1:item->value_type==s::SettingValueType::INTEGER?2:0;
    snprintf(row->key,sizeof row->key,"%s",key.c_str());
    snprintf(row->label,sizeof row->label,"%s",item->label.c_str());
    row->count=item->labels.size()<=24?unsigned(item->labels.size()):0;
    for(unsigned j=0;j<row->count;j++)snprintf(row->options[j],96,"%s",item->labels[j].c_str());
    return 1;
}
