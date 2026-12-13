#ifndef RT4SV_STORAGE_SETTINGS_H
#define RT4SV_STORAGE_SETTINGS_H

#include "../data/storage_policy.h"
#include <QSettings>

inline constexpr auto spectralStorageSetting = "Performance/spectralStorageMode";

inline StoragePreference configuredSpectralStorage()
{
    const auto value = QSettings("NCU", "RT4SV++").value(spectralStorageSetting, "auto").toString();
    if (value == "exact_lazy") return StoragePreference::ExactLazy;
    if (value == "exact_full") return StoragePreference::ExactFull;
    return StoragePreference::Automatic;
}

inline void setConfiguredSpectralStorage(StoragePreference preference)
{
    const auto id = storageId(preference);
    QSettings("NCU", "RT4SV++").setValue(spectralStorageSetting, QString::fromLatin1(id.data(), id.size()));
}

#endif
