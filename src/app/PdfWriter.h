#pragma once

#include <ms/core/Result.h>

#include <juce_graphics/juce_graphics.h>

#include <vector>

namespace ms::app
{
    /** Writes images as the pages of a PDF, one image filling each page (ADR-0038). Pages
        are greyscale, Flate-compressed, so black-on-white sheet music stays sharp. No fonts,
        no external tools: the file is built by hand from the PDF 1.4 object syntax. */
    core::Result writeImagesAsPdf (const juce::File&, const std::vector<juce::Image>& pages,
                                   float pageWidthPoints = 595.276f, float pageHeightPoints = 841.89f);   // A4

    /** Splits a tall image into page images at the given break rows (ascending y in the
        image), each no taller than `pageHeight`; a part taller than a page is cut where it
        must. The last page is padded white to the page height. */
    [[nodiscard]] std::vector<juce::Image> paginate (const juce::Image&, int pageHeight, const std::vector<int>& breaks);
}
