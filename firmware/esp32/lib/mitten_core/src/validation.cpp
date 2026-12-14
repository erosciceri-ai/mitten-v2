#include "validation.h"
#include "mitten_config.h"
#include <cmath>
#include <cstdio>
#include <cstring>

namespace mitten {

static bool isJsonNumber(const JsonVariantConst& v, double& out) {
  if (v.is<bool>()) return false;
  if (v.is<int64_t>()) {
    out = static_cast<double>(v.as<int64_t>());
    return std::isfinite(out);
  }
  if (v.is<double>()) {
    out = v.as<double>();
    return std::isfinite(out);
  }
  return false;
}

static bool isJsonStrictInt(const JsonVariantConst& v, int64_t& out) {
  if (v.is<bool>()) return false;
  if (!v.is<int64_t>()) return false;
  out = v.as<int64_t>();
  return true;
}

bool isValueInDimensionRange(double value, int dimIdx) {
  if (!std::isfinite(value)) return false;
  if (dimIdx < 5) {
    return value >= FLEX_VALUE_MIN && value <= FLEX_VALUE_MAX;
  }
  return value >= MPU_VALUE_MIN && value <= MPU_VALUE_MAX;
}

bool validateGestureMetadata(const JsonObjectConst& obj, std::vector<std::string>& errors) {
  size_t before = errors.size();

  int64_t gid = 0;
  if (!isJsonStrictInt(obj["id"], gid)) {
    errors.push_back("id must be an integer");
  } else if (gid < GESTURE_ID_MIN || gid > GESTURE_ID_MAX) {
    errors.push_back("id must be between 1 and 2147483647");
  }

  JsonVariantConst nameVar = obj["name"];
  if (!nameVar.is<const char*>()) {
    errors.push_back("name must be a string");
  } else {
    const char* name = nameVar.as<const char*>();
    size_t codepoints = 0;
    bool hasControl = false;
    bool hasNonSpace = false;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(name); *p; ++p) {
      if ((*p & 0xC0) != 0x80) codepoints += 1;
      if (*p < 32 || *p == 127) hasControl = true;
      if (*p != ' ' && *p != '\t' && *p != '\n' && *p != '\r') hasNonSpace = true;
    }
    if (codepoints < 1 || !hasNonSpace) {
      errors.push_back("name must be at least 1 character");
    }
    if (codepoints > GESTURE_NAME_MAX_CODEPOINTS) {
      errors.push_back("name must be at most 60 Unicode code points");
    }
    if (hasControl) {
      errors.push_back("name must not contain control characters");
    }
  }

  int64_t track = 0;
  if (!isJsonStrictInt(obj["audioTrack"], track)) {
    errors.push_back("audioTrack must be an integer");
  } else if (track < 1 || track > AUDIO_TRACKS) {
    errors.push_back("audioTrack must be between 1 and 50");
  }

  return errors.size() == before;
}

bool validateGestureData(const JsonObjectConst& data, std::vector<std::string>& errors, GestureSummary* outSummary) {
  size_t before = errors.size();

  static const char* kIncompatible[] = {
      "id", "name", "audioTrack", "nombre", "tipo", "min", "max", "prom", "muestras"};
  for (const char* key : kIncompatible) {
    if (!data[key].isNull()) {
      errors.push_back(std::string(key) + " is incompatible with GestureData version 1");
    }
  }

  int64_t version = 0;
  if (!isJsonStrictInt(data["version"], version) || version != 1) {
    errors.push_back("version must be 1");
  }

  int64_t dims = 0;
  if (!isJsonStrictInt(data["dimensions"], dims) || dims != 7) {
    errors.push_back("dimensions must be 7");
  }

  static const char* kExpectedOrder[7] = {"flex1", "flex2", "flex3", "flex4", "flex5", "mpuX", "mpuY"};
  JsonVariantConst dimOrder = data["dimensionOrder"];
  if (!dimOrder.is<JsonArrayConst>() || dimOrder.as<JsonArrayConst>().size() != 7) {
    errors.push_back("dimensionOrder must be an array of 7 strings");
  } else {
    JsonArrayConst arr = dimOrder.as<JsonArrayConst>();
    bool match = true;
    for (int i = 0; i < 7; ++i) {
      if (!arr[i].is<const char*>() || std::strcmp(arr[i].as<const char*>(), kExpectedOrder[i]) != 0) {
        match = false;
        break;
      }
    }
    if (!match) {
      errors.push_back("dimensionOrder must match fixed order: flex1,flex2,flex3,flex4,flex5,mpuX,mpuY");
    }
  }

  JsonVariantConst units = data["units"];
  if (!units.is<JsonObjectConst>() ||
      !units["flex"].is<const char*>() || std::strcmp(units["flex"].as<const char*>(), "adc12") != 0 ||
      !units["mpu"].is<const char*>() || std::strcmp(units["mpu"].as<const char*>(), "degrees") != 0) {
    errors.push_back("units must be {flex: \"adc12\", mpu: \"degrees\"}");
  }

  JsonVariantConst samplesVar = data["samples"];
  size_t samplesLen = 0;
  if (!samplesVar.is<JsonArrayConst>() || samplesVar.as<JsonArrayConst>().size() == 0) {
    errors.push_back("samples must be a non-empty array");
  } else {
    JsonArrayConst samples = samplesVar.as<JsonArrayConst>();
    samplesLen = samples.size();
    size_t idx = 0;
    for (JsonVariantConst rowVar : samples) {
      if (!rowVar.is<JsonArrayConst>() || rowVar.as<JsonArrayConst>().size() != 7) {
        errors.push_back("samples row must be an array of 7 numbers");
        idx++;
        continue;
      }
      JsonArrayConst row = rowVar.as<JsonArrayConst>();
      for (int d = 0; d < 7; ++d) {
        double val = 0.0;
        if (!isJsonNumber(row[d], val)) {
          errors.push_back("sample value must be a number");
        } else if (!isValueInDimensionRange(val, d)) {
          char msg[96];
          std::snprintf(msg, sizeof(msg), "samples[%u][%d] out of range", (unsigned)idx, d);
          errors.push_back(msg);
        }
      }
      idx++;
    }
  }

  JsonVariantConst summaryVar = data["summary"];
  if (!summaryVar.is<JsonObjectConst>()) {
    errors.push_back("summary must be an object with min, max, mean arrays");
  } else {
    JsonObjectConst summary = summaryVar.as<JsonObjectConst>();
    GestureSummary parsed{};
    bool allValid = true;
    const char* keys[3] = {"min", "max", "mean"};
    double* dests[3] = {parsed.min, parsed.max, parsed.mean};
    for (int k = 0; k < 3; ++k) {
      JsonVariantConst arrVar = summary[keys[k]];
      if (!arrVar.is<JsonArrayConst>() || arrVar.as<JsonArrayConst>().size() != 7) {
        errors.push_back(std::string("summary.") + keys[k] + " must be an array of 7 numbers");
        allValid = false;
        continue;
      }
      JsonArrayConst arr = arrVar.as<JsonArrayConst>();
      for (int i = 0; i < 7; ++i) {
        double val = 0.0;
        if (!isJsonNumber(arr[i], val) || !isValueInDimensionRange(val, i)) {
          errors.push_back(std::string("summary.") + keys[k] + " value invalid");
          allValid = false;
        } else {
          dests[k][i] = val;
        }
      }
    }
    if (allValid) {
      for (int i = 0; i < 7; ++i) {
        if (!(parsed.min[i] <= parsed.mean[i] && parsed.mean[i] <= parsed.max[i])) {
          errors.push_back("summary: min <= mean <= max violated");
          allValid = false;
          break;
        }
      }
      if (allValid && outSummary) {
        *outSummary = parsed;
      }
    }
  }

  int64_t sampleCount = 0;
  if (!isJsonStrictInt(data["sampleCount"], sampleCount) || sampleCount < 1) {
    errors.push_back("sampleCount must be an integer >= 1");
  } else if (samplesLen > 0 && static_cast<size_t>(sampleCount) != samplesLen) {
    errors.push_back("sampleCount must match samples.length");
  }

  int64_t capDur = 0;
  if (!isJsonStrictInt(data["captureDurationMs"], capDur) || capDur <= 0 || capDur > 10000) {
    errors.push_back("captureDurationMs must be an integer between 1 and 10000");
  }

  int64_t sampPer = 0;
  if (!isJsonStrictInt(data["samplingPeriodMs"], sampPer) || sampPer <= 0 || sampPer > 1000) {
    errors.push_back("samplingPeriodMs must be an integer between 1 and 1000");
  }

  return errors.size() == before;
}

bool validateGesture(const JsonObjectConst& gesture, std::vector<std::string>& errors, GestureSlot* outSlot) {
  size_t before = errors.size();
  validateGestureMetadata(gesture, errors);

  JsonVariantConst dataVar = gesture["data"];
  GestureSummary summary{};
  if (!dataVar.is<JsonObjectConst>()) {
    errors.push_back("Gesture must have a data property");
  } else {
    validateGestureData(dataVar.as<JsonObjectConst>(), errors, &summary);
  }

  if (errors.size() == before && outSlot) {
    outSlot->id = gesture["id"].as<int32_t>();
    outSlot->audioTrack = gesture["audioTrack"].as<int>();
    outSlot->name = gesture["name"].is<const char*>() ? gesture["name"].as<const char*>() : "";
    outSlot->summary = summary;
  }
  return errors.size() == before;
}

} // namespace mitten
