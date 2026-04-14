#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/../.." && pwd)"
REPO_DIR="$(cd "${ROOT_DIR}/.." && pwd)"

find_converter() {
  local candidates=(
    "${REPO_DIR}/build/MNNConvert"
    "${ROOT_DIR}/build/MNNConvert"
  )
  local path=""
  for path in "${candidates[@]}"; do
    if [[ -x "${path}" ]]; then
      echo "${path}"
      return 0
    fi
  done
  if command -v MNNConvert >/dev/null 2>&1; then
    command -v MNNConvert
    return 0
  fi
  return 1
}

convert_one() {
  local converter="$1"
  local onnx_model="$2"
  local mnn_model="$3"

  if [[ ! -f "${onnx_model}" ]]; then
    echo "ONNX model not found: ${onnx_model}"
    return 1
  fi

  mkdir -p "$(dirname "${mnn_model}")"
  echo "Converting:"
  echo "  ONNX: ${onnx_model}"
  echo "  MNN : ${mnn_model}"
  "${converter}" \
    -f ONNX \
    --modelFile "${onnx_model}" \
    --MNNModel "${mnn_model}" \
    --allowCustomOp
  echo "  Done."
}

if [[ $# -lt 1 ]]; then
  echo "Usage:"
  echo "  $0 <onnx_model_path> [mnn_output_path]"
  echo "  $0 <asr_model_dir> [mnn_output_dir]"
  echo
  echo "Examples:"
  echo "  $0 \"${ROOT_DIR}/assets/models/asr\""
  echo "  $0 \"${ROOT_DIR}/assets/models/asr/encoder_model.onnx\""
  exit 1
fi

CONVERTER="$(find_converter || true)"
if [[ -z "${CONVERTER}" ]]; then
  echo "Missing MNNConvert."
  echo "Expected one of:"
  echo "  ${REPO_DIR}/build/MNNConvert"
  echo "  ${ROOT_DIR}/build/MNNConvert"
  echo "  or PATH entry 'MNNConvert'"
  echo "Please build MNN converter first."
  exit 1
fi

INPUT_PATH="$1"
OUTPUT_PATH="${2:-}"

if [[ -d "${INPUT_PATH}" ]]; then
  MODEL_DIR="${INPUT_PATH%/}"
  OUT_DIR="${OUTPUT_PATH:-${MODEL_DIR}}"
  ENC_ONNX="${MODEL_DIR}/encoder_model.onnx"
  DEC_ONNX="${MODEL_DIR}/decoder_model.onnx"
  ENC_MNN="${OUT_DIR}/encoder_model.mnn"
  DEC_MNN="${OUT_DIR}/decoder_model.mnn"

  echo "[1/2] ASR encoder ONNX -> MNN (single-file)"
  convert_one "${CONVERTER}" "${ENC_ONNX}" "${ENC_MNN}"
  echo "[2/2] ASR decoder ONNX -> MNN (single-file)"
  convert_one "${CONVERTER}" "${DEC_ONNX}" "${DEC_MNN}"
  echo
  echo "Finished."
  echo "  ${ENC_MNN}"
  echo "  ${DEC_MNN}"
  exit 0
fi

ONNX_MODEL="${INPUT_PATH}"
if [[ -n "${OUTPUT_PATH}" ]]; then
  MNN_MODEL="${OUTPUT_PATH}"
elif [[ "${ONNX_MODEL}" == *.onnx ]]; then
  MNN_MODEL="${ONNX_MODEL%.onnx}.mnn"
else
  MNN_MODEL="${ONNX_MODEL}.mnn"
fi

echo "[1/1] ONNX -> MNN (single-file)"
convert_one "${CONVERTER}" "${ONNX_MODEL}" "${MNN_MODEL}"
echo "Finished."
echo "  ${MNN_MODEL}"
