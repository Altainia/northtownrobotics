#pragma once

// The single public entry point for the QR module. A caller outside qr/
// (the claim-link UI, in particular) should include only this header
// rather than reaching into the individual pieces — encoder, matrix, svg —
// directly: those are the module's internals, and svg_for() below is the
// one call it needs.
#include "qr/encoder.hpp" // qr::encode_error, the one way svg_for() can fail
#include "qr/svg.hpp"     // qr::svg_for(text, aria_label) -> inline SVG
