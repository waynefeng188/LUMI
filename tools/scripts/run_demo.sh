#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/../.." && pwd)"
LANG_OR_MODEL="${1:-en}"
INPUT_TEXT="${2:-}"
WAV_PATH="${3:-${ROOT_DIR}/examples/cli/dist/output.wav}"
SAMPLE_RATE="${4:-24000}"
ESPEAK_DATA_PATH="${ROOT_DIR}/assets/linguistic"

if [[ ! "${SAMPLE_RATE}" =~ ^[0-9]+$ ]]; then
  echo "Invalid sample rate: ${SAMPLE_RATE}"
  echo "Usage:"
  echo "  ./run_demo.sh <en|zh|model_path> \"<text>\" <output.wav> [sample_rate] [voice_path] [espeak_data_root]"
  exit 1
fi

MODEL_PATH=""
VOICE_PATH=""
TOKENIZER_PATH=""
case "${LANG_OR_MODEL}" in
  en)
    MODEL_PATH="${ROOT_DIR}/assets/models/tts/kokoro/en/model.mnn"
    VOICE_PATH="${ROOT_DIR}/assets/voices/en/af.bin"
    TOKENIZER_PATH="${ROOT_DIR}/assets/voices/en/tokenizer.json"
    ;;
  zh|zh_cn|cn)
    MODEL_PATH="${ROOT_DIR}/assets/models/tts/kokoro/zh_cn/model.mnn"
    VOICE_PATH="${ROOT_DIR}/assets/voices/zh_cn/af_maple.bin"
    TOKENIZER_PATH="${ROOT_DIR}/assets/voices/zh_cn/tokenizer.json"
    ;;
  *)
    MODEL_PATH="${LANG_OR_MODEL}"
    lower_model="$(echo "${MODEL_PATH}" | tr '[:upper:]' '[:lower:]')"
    if [[ "${lower_model}" == *"zh_cn"* ]]; then
      VOICE_PATH="${ROOT_DIR}/assets/voices/zh_cn/af_maple.bin"
      TOKENIZER_PATH="${ROOT_DIR}/assets/voices/zh_cn/tokenizer.json"
    else
      VOICE_PATH="${ROOT_DIR}/assets/voices/en/af.bin"
      TOKENIZER_PATH="${ROOT_DIR}/assets/voices/en/tokenizer.json"
    fi
    ;;
esac

if [[ $# -ge 5 ]]; then
  VOICE_PATH="$5"
fi

if [[ $# -ge 6 ]]; then
  ESPEAK_DATA_PATH="$6"
fi

if [[ -z "${INPUT_TEXT}" ]]; then
  if [[ "${LANG_OR_MODEL}" == "zh" || "${LANG_OR_MODEL}" == "zh_cn" || "${LANG_OR_MODEL}" == "cn" ]]; then
    INPUT_TEXT="你好，欢迎使用MNN中文语音合成演示。"
  else
    INPUT_TEXT="Hello, welcome to this MNN Kokoro demo."
  fi
fi

if [[ ! -f "${ROOT_DIR}/examples/cli/dist/offline_tts_cli" ]]; then
  echo "Binary not found, building first..."
  "${ROOT_DIR}/tools/scripts/build_linux.sh"
fi

if [[ ! -f "${MODEL_PATH}" ]]; then
  echo "Model file not found: ${MODEL_PATH}"
  echo "Please make sure Kokoro model assets exist under:"
  echo "  ${ROOT_DIR}/assets/models/tts/kokoro"
  exit 1
fi

if [[ ! -f "${TOKENIZER_PATH}" ]]; then
  echo "Tokenizer file not found: ${TOKENIZER_PATH}"
  echo "Missing tokenizer causes: Failed to build input_ids for segment"
  exit 1
fi

if [[ ! -f "${VOICE_PATH}" ]]; then
  echo "Voice file not found: ${VOICE_PATH}"
  exit 1
fi

export LD_LIBRARY_PATH="${ROOT_DIR}/runtimes/mnn/lib:${ROOT_DIR}/runtimes/espeak_ng/lib:${LD_LIBRARY_PATH:-}"
"${ROOT_DIR}/examples/cli/dist/offline_tts_cli" "${LANG_OR_MODEL}" "${INPUT_TEXT}" "${WAV_PATH}" "${SAMPLE_RATE}" "${VOICE_PATH}" "${ESPEAK_DATA_PATH}"
