#include "PdfWriter.h"

namespace ms::app
{
    namespace
    {
        juce::MemoryBlock deflate (const void* data, size_t size)
        {
            juce::MemoryOutputStream out;
            {
                // zlib format (header and Adler-32), which is what PDF's FlateDecode expects.
                juce::GZIPCompressorOutputStream z (out, 9);
                z.write (data, size);
                z.flush();
            }
            return out.getMemoryBlock();
        }

        juce::MemoryBlock greyPixels (const juce::Image& image)
        {
            const juce::Image::BitmapData bits (image, juce::Image::BitmapData::readOnly);
            juce::MemoryBlock grey (static_cast<size_t> (image.getWidth() * image.getHeight()));
            auto* p = static_cast<std::uint8_t*> (grey.getData());
            for (int y = 0; y < image.getHeight(); ++y)
                for (int x = 0; x < image.getWidth(); ++x)
                {
                    const auto c = bits.getPixelColour (x, y);
                    // Composite over white, then luma.
                    const auto a = c.getFloatAlpha();
                    const auto luma = 0.299f * c.getFloatRed() + 0.587f * c.getFloatGreen() + 0.114f * c.getFloatBlue();
                    *p++ = static_cast<std::uint8_t> (juce::jlimit (0.0f, 255.0f, std::round ((luma * a + (1.0f - a)) * 255.0f)));
                }
            return grey;
        }
    }

    core::Result writeImagesAsPdf (const juce::File& file, const std::vector<juce::Image>& pages,
                                   float pageWidth, float pageHeight)
    {
        if (pages.empty())
            return core::Result::failure ("There is nothing to print.");
        for (const auto& page : pages)
            if (! page.isValid() || page.getWidth() <= 0 || page.getHeight() <= 0)
                return core::Result::failure ("A page could not be drawn.");

        juce::MemoryOutputStream pdf;
        std::vector<juce::int64> offsets;   // byte offset of each object, objects numbered from 1
        auto beginObject = [&]
        {
            offsets.push_back (pdf.getPosition());
            pdf << juce::String (static_cast<int> (offsets.size())) << " 0 obj\n";
            return static_cast<int> (offsets.size());
        };

        pdf << "%PDF-1.4\n%\xe2\xe3\xcf\xd3\n";
        // 1: catalog, 2: page tree; then per page: page, contents, image.
        const auto count = static_cast<int> (pages.size());
        auto pageObject = [] (int i) { return 3 + i * 3; };

        beginObject();
        pdf << "<< /Type /Catalog /Pages 2 0 R >>\nendobj\n";
        beginObject();
        pdf << "<< /Type /Pages /Count " << juce::String (count) << " /Kids [";
        for (int i = 0; i < count; ++i)
            pdf << juce::String (pageObject (i)) << " 0 R ";
        pdf << "] >>\nendobj\n";

        const auto w = juce::String (pageWidth, 3), h = juce::String (pageHeight, 3);
        for (int i = 0; i < count; ++i)
        {
            const auto& image = pages[static_cast<size_t> (i)];
            beginObject();
            pdf << "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 " << w << " " << h << "] "
                << "/Resources << /XObject << /Im0 " << juce::String (pageObject (i) + 2) << " 0 R >> >> "
                << "/Contents " << juce::String (pageObject (i) + 1) << " 0 R >>\nendobj\n";

            const auto drawing = "q " + w + " 0 0 " + h + " 0 0 cm /Im0 Do Q\n";
            beginObject();
            pdf << "<< /Length " << juce::String (drawing.length()) << " >>\nstream\n" << drawing << "endstream\nendobj\n";

            const auto grey = greyPixels (image);
            const auto packed = deflate (grey.getData(), grey.getSize());
            beginObject();
            pdf << "<< /Type /XObject /Subtype /Image /Width " << juce::String (image.getWidth())
                << " /Height " << juce::String (image.getHeight())
                << " /ColorSpace /DeviceGray /BitsPerComponent 8 /Filter /FlateDecode /Length "
                << juce::String (static_cast<juce::int64> (packed.getSize())) << " >>\nstream\n";
            pdf.write (packed.getData(), packed.getSize());
            pdf << "\nendstream\nendobj\n";
        }

        const auto xref = pdf.getPosition();
        pdf << "xref\n0 " << juce::String (static_cast<int> (offsets.size()) + 1) << "\n0000000000 65535 f \n";
        for (const auto offset : offsets)
            pdf << juce::String (offset).paddedLeft ('0', 10) << " 00000 n \n";
        pdf << "trailer\n<< /Size " << juce::String (static_cast<int> (offsets.size()) + 1) << " /Root 1 0 R >>\nstartxref\n"
            << juce::String (xref) << "\n%%EOF\n";

        // Write next to the target first, so a failed write leaves any old file intact.
        const auto temp = file.getSiblingFile (file.getFileName() + ".part");
        if (! temp.replaceWithData (pdf.getData(), pdf.getDataSize()))
            return core::Result::failure ("Cannot write " + file.getFullPathName().toStdString());
        if (! temp.moveFileTo (file))
        {
            temp.deleteFile();
            return core::Result::failure ("Cannot replace " + file.getFullPathName().toStdString());
        }
        return core::Result::success();
    }

    std::vector<juce::Image> paginate (const juce::Image& image, int pageHeight, const std::vector<int>& breaks)
    {
        std::vector<juce::Image> pages;
        if (! image.isValid() || pageHeight <= 0)
            return pages;
        int top = 0;
        while (top < image.getHeight())
        {
            // The lowest break that still fits on this page; else cut at the page height.
            int bottom = std::min (image.getHeight(), top + pageHeight);
            if (bottom < image.getHeight())
            {
                int best = -1;
                for (const auto b : breaks)
                    if (b > top && b <= bottom)
                        best = b;
                if (best > top)
                    bottom = best;
            }
            juce::Image page (juce::Image::RGB, image.getWidth(), pageHeight, false);
            juce::Graphics g (page);
            g.fillAll (juce::Colours::white);
            g.drawImage (image, 0, 0, image.getWidth(), bottom - top, 0, top, image.getWidth(), bottom - top);
            pages.push_back (page);
            top = bottom;
        }
        return pages;
    }
}
