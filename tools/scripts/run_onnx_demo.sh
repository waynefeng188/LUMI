#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/../.." && pwd)"
REPO_DIR="$(cd "${ROOT_DIR}/.." && pwd)"
CONVERTER="${REPO_DIR}/build/MNNConvert"

if [[ $# -lt 1 ]]; then
  echo "Usage: $0 <onnx_model_path> [mnn_output_path]"
  echo "Example:"
  echo "  $0 \"${ROOT_DIR}/assets/models/tts/onnx/kokoro/model_q8f16.onnx\""
  exit 1
fi

ONNX_MODEL="$1"
MNN_MODEL="${2:-${ROOT_DIR}/assets/models/tts/mnn/$(basename "${ONNX_MODEL%.onnx}").mnn}"

if [[ ! -f "${ONNX_MODEL}" ]]; then
  echo "ONNX model not found: ${ONNX_MODEL}"
  exit 1
fi

if [[ ! -x "${CONVERTER}" ]]; then
  echo "Missing MNNConvert: ${CONVERTER}"
  echo "Please build MNN first."
  exit 1
fi

mkdir -p "$(dirname "${MNN_MODEL}")"

echo "[1/2] Converting ONNX -> MNN..."
set +e
"${CONVERTER}" \
  -f ONNX \
  --modelFile "${ONNX_MODEL}" \
  --MNNModel "${MNN_MODEL}" \
  --allowCustomOp \
  --saveExternalData
convert_status=$?
set -e

if [[ ${convert_status} -ne 0 || ! -f "${MNN_MODEL}" ]]; then
  echo
  echo "ONNX -> MNN conversion failed for:"
  echo "  ${ONNX_MODEL}"
  echo
  echo "If this is Kokoro model_q8f16.onnx, current MNNConvert may crash due to"
  echo "ONNX optional inputs (LSTM/Resize) in that graph."
  echo
  echo "Try one of these options:"
  echo "  1) Use a non-q8f16 ONNX variant (fp32/fp16) and convert again."
  echo "  2) Re-export ONNX with a lower opset and simplified graph, then convert."
  echo "  3) Update MNN to a newer converter build and retry."
  exit 1
fi

echo "[2/2] Running MNN demo with converted model..."
"${ROOT_DIR}/tools/scripts/run_demo.sh" "${MNN_MODEL}"
