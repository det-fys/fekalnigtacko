#pragma once

#include <string>

class Settings
{
public:
    Settings();

    void Load() const;

    void TrySave(float time);
    void Save() const;

private:
    float last_save_time_ = 0.0f;

};