// Compile in the same TU as the pinned addon. No private runtime pointers cross the ABI.
extern "C" __declspec(dllexport) int CFSetting81(unsigned i,float* value,int write) {
    namespace s = renodx::utils::settings;
    static constexpr const char* keys[]={"ToneMapPeakNits","ToneMapGameNits","ToneMapUINits",
        "ColorGradeExposure","ColorGradeContrast","ColorGradeSaturation"};
    if(i>=6||!value||!s::settings)return 0;
    auto* item=s::FindSetting(keys[i]);
    if(!item || !item->HasNumericValue())return 0;
    const float factor=i>=4?50.f:1.f;
    if(write){
        if(!std::isfinite(*value))return 0;
        const float raw=std::clamp(*value*factor,item->min,item->max);
        if(!s::UpdateSetting(keys[i],raw))return 0;
        item->WriteToConfig(item->is_global?s::global_name:s::GetCurrentPresetName());
    }
    *value=item->GetValue()/factor;
    return 1;
}
