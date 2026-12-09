#pragma once

#include <ArduinoJson.h>
#include <string>
#include <vector>
#include "mitten_types.h"

namespace mitten {

bool isValueInDimensionRange(double value, int dimIdx);
bool validateGestureMetadata(const JsonObjectConst& obj, std::vector<std::string>& errors);
bool validateGestureData(const JsonObjectConst& data, std::vector<std::string>& errors, GestureSummary* outSummary = nullptr);
bool validateGesture(const JsonObjectConst& gesture, std::vector<std::string>& errors, GestureSlot* outSlot = nullptr);

} // namespace mitten
