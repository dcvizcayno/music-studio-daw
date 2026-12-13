#include "Video.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace ms::app::video
{
    namespace
    {
        /** FFmpeg's input arguments for a local file (audit M10): only the file protocol may be
            opened, so a crafted path or a playlist inside the file cannot reach the network or
            other protocols, and the "file:" prefix keeps a name such as "concat:..." a file name. */
        juce::StringArray localInput (const juce::File& file)
        {
            return { "-protocol_whitelist", "file", "-i", "file:" + file.getFullPathName() };
        }

        juce::StringArray join (juce::StringArray a, const juce::StringArray& b)
        {
            a.addArray (b);
            return a;
        }

        /** Runs a program, collecting its standard output (binary safe). False on a start
            failure, a timeout or a non-zero exit; `error` then says which. */
        bool runForOutput (const juce::StringArray& args, int timeoutMs, juce::MemoryBlock& out, juce::String& error,
                           size_t maxBytes = 64 * 1024 * 1024)
        {
            juce::ChildProcess child;
            if (! child.start (args, juce::ChildProcess::wantStdOut))
            {
                error = "could not start " + juce::File (args[0]).getFileName();
                return false;
            }
            juce::MemoryOutputStream stream (out, false);
            const auto deadline = juce::Time::getMillisecondCounter() + static_cast<juce::uint32> (timeoutMs);
            char buffer[65536];
            while (true)
            {
                const auto n = child.readProcessOutput (buffer, sizeof (buffer));
                if (n > 0)
                {
                    stream.write (buffer, static_cast<size_t> (n));
                    if (stream.getDataSize() > maxBytes) { child.kill(); error = "too much output"; return false; }
                }
                else if (! child.isRunning())
                    break;
                else
                    juce::Thread::sleep (2);
                if (juce::Time::getMillisecondCounter() > deadline)
                {
                    child.kill();
                    error = "FFmpeg took too long";
                    return false;
                }
            }
            stream.flush();
            if (const auto code = child.getExitCode(); code != 0)
            {
                error = "FFmpeg could not read this file";
                return false;
            }
            return true;
        }

        double rateOf (const juce::String& fraction)
        {
            const auto num = fraction.upToFirstOccurrenceOf ("/", false, false).getDoubleValue();
            const auto den = fraction.contains ("/") ? fraction.fromFirstOccurrenceOf ("/", false, false).getDoubleValue() : 1.0;
            return den > 0.0 && std::isfinite (num / den) ? num / den : 0.0;
        }

        juce::String seconds3 (double s) { return juce::String (std::max (0.0, s), 3); }
    }

    juce::String importPatterns() { return "*.mp4;*.m4v;*.mov;*.mkv;*.webm;*.avi;*.wmv;*.mpg;*.mpeg"; }

    Tools findTools (const juce::String& preferredFolder, bool refresh)
    {
        static std::mutex cacheLock;
        static std::optional<Tools> cached;
        static juce::String cachedFor;
        std::lock_guard<std::mutex> guard (cacheLock);
        if (cached && ! refresh && cachedFor == preferredFolder)
            return *cached;

#if JUCE_WINDOWS
        const juce::String suffix = ".exe";
        const auto separator = ";";
#else
        const juce::String suffix;
        const auto separator = ":";
#endif
        juce::StringArray folders;
        if (preferredFolder.isNotEmpty())
            folders.add (preferredFolder);
        folders.addTokens (juce::SystemStats::getEnvironmentVariable ("PATH", {}), separator, "\"");
#if JUCE_WINDOWS
        const auto programs = juce::File::getSpecialLocation (juce::File::globalApplicationsDirectory);
        folders.add (programs.getChildFile ("ffmpeg\\bin").getFullPathName());
        folders.add ("C:\\ffmpeg\\bin");
        folders.add (juce::File::getSpecialLocation (juce::File::windowsLocalAppData).getChildFile ("Microsoft\\WinGet\\Links").getFullPathName());
#else
        // Apps started from the Finder or a desktop menu do not see the shell's PATH.
        for (const auto* f : { "/opt/homebrew/bin", "/usr/local/bin", "/opt/local/bin", "/usr/bin", "/snap/bin" })
            folders.add (f);
#endif
        folders.removeEmptyStrings();

        Tools t;
        for (const auto& folder : folders)
        {
            const juce::File dir (folder.unquoted());
            if (! juce::File::isAbsolutePath (dir.getFullPathName()))
                continue;
            const auto ffmpeg = dir.getChildFile ("ffmpeg" + suffix);
            const auto ffprobe = dir.getChildFile ("ffprobe" + suffix);
            if (ffmpeg.existsAsFile() && ffprobe.existsAsFile())
            {
                t.ffmpeg = ffmpeg;
                t.ffprobe = ffprobe;
                break;
            }
        }
        cached = t;
        cachedFor = preferredFolder;
        return t;
    }

    juce::String installHint()
    {
#if JUCE_MAC
        return "Install FFmpeg (for example with Homebrew: brew install ffmpeg), then try again.";
#elif JUCE_WINDOWS
        return "Install FFmpeg (for example: winget install ffmpeg), then restart Music Studio.";
#else
        return "Install FFmpeg with your package manager (for example: sudo apt install ffmpeg), then try again.";
#endif
    }

    Info probe (const Tools& tools, const juce::File& file)
    {
        Info info;
        if (! tools.found()) { info.error = "FFmpeg is not installed. " + installHint(); return info; }
        if (! file.existsAsFile()) { info.error = "the file is missing"; return info; }

        juce::MemoryBlock out;
        juce::String error;
        if (! runForOutput (join ({ tools.ffprobe.getFullPathName(), "-v", "error", "-select_streams", "v:0",
                                    "-show_entries", "stream=codec_name,width,height,avg_frame_rate,r_frame_rate,duration:format=duration",
                                    "-of", "json" }, localInput (file)), 15000, out, error, 1024 * 1024))
        {
            info.error = error;
            return info;
        }
        const auto json = juce::JSON::parse (out.toString());
        const auto* streams = json["streams"].getArray();
        const auto stream = streams != nullptr && ! streams->isEmpty() ? streams->getReference (0) : juce::var();
        if (! stream.isObject())
        {
            info.error = "this file has no video picture";
            return info;
        }
        info.codec = stream["codec_name"].toString();
        info.width = static_cast<int> (stream["width"]);
        info.height = static_cast<int> (stream["height"]);
        info.fps = rateOf (stream["avg_frame_rate"].toString());
        if (info.fps <= 0.0 || info.fps > 1000.0) info.fps = rateOf (stream["r_frame_rate"].toString());
        if (info.fps <= 0.0 || info.fps > 1000.0) info.fps = 25.0;
        info.duration = stream["duration"].toString().getDoubleValue();
        if (info.duration <= 0.0) info.duration = json["format"]["duration"].toString().getDoubleValue();
        if (info.width <= 0 || info.height <= 0 || info.duration <= 0.0 || ! std::isfinite (info.duration))
        {
            info.error = "FFmpeg could not read the picture size or length of this file";
            return info;
        }
        info.hasVideo = true;
        return info;
    }

    juce::Image frameAt (const Tools& tools, const juce::File& file, double seconds, int width, juce::String* error)
    {
        juce::String problem;
        juce::MemoryBlock out;
        width = std::clamp (width, 16, 3840) / 2 * 2;
        if (! tools.found())
            problem = "FFmpeg is not installed";
        else if (runForOutput (join (join ({ tools.ffmpeg.getFullPathName(), "-v", "error", "-nostdin", "-ss", seconds3 (seconds) },
                                           localInput (file)),
                                     { "-an", "-sn", "-frames:v", "1",
                                       "-vf", "scale=" + juce::String (width) + ":-2", "-f", "image2pipe", "-vcodec", "png", "-" }),
                               15000, out, problem))
        {
            if (auto image = juce::ImageFileFormat::loadFrom (out.getData(), out.getSize()); image.isValid())
                return image;
            problem = "no picture at " + seconds3 (seconds) + " s";
        }
        if (error != nullptr) *error = problem;
        return {};
    }

    juce::String timecode (double seconds, double fps)
    {
        const bool negative = seconds < 0.0;
        seconds = std::abs (seconds);
        const auto rate = fps > 0.0 ? fps : 25.0;
        auto whole = static_cast<long long> (std::floor (seconds));
        auto frames = static_cast<int> (std::floor ((seconds - static_cast<double> (whole)) * rate + 1.0e-6));
        if (frames >= static_cast<int> (std::ceil (rate))) { frames = 0; ++whole; }
        return juce::String (negative ? "-" : "") + juce::String (whole / 3600).paddedLeft ('0', 2) + ":"
             + juce::String ((whole / 60) % 60).paddedLeft ('0', 2) + ":" + juce::String (whole % 60).paddedLeft ('0', 2) + ":"
             + juce::String (frames).paddedLeft ('0', 2);
    }

    // ------------------------------------------------------------------------- stream
    FrameStream::FrameStream (Tools t, juce::File f, double s, int w, int h, double r)
        : juce::Thread ("Video frames"), tools (std::move (t)), file (std::move (f)), start (std::max (0.0, s)),
          fps (std::clamp (r, 1.0, 60.0)), width (std::clamp (w, 16, 1920) / 2 * 2), height (std::clamp (h, 16, 1080) / 2 * 2)
    {
        startThread();
    }

    FrameStream::~FrameStream()
    {
        signalThreadShouldExit();
        stopThread (3000);
    }

    juce::Image FrameStream::frameFor (double seconds, double* frameTime)
    {
        const auto index = static_cast<long> (std::floor ((seconds - start) * fps + 1.0e-6));
        wanted.store (index);
        std::lock_guard<std::mutex> guard (lock);
        auto it = frames.upper_bound (index);
        if (it == frames.begin())
            return {};
        --it;
        auto image = it->second;
        if (frameTime != nullptr)
            *frameTime = start + static_cast<double> (it->first) / fps;
        frames.erase (frames.begin(), it);   // older frames are no longer needed
        return image;
    }

    void FrameStream::run()
    {
        juce::ChildProcess child;
        const juce::String scale = "scale=" + juce::String (width) + ":" + juce::String (height) + ",fps=" + juce::String (fps, 3);
        if (! child.start (join (join ({ tools.ffmpeg.getFullPathName(), "-v", "error", "-nostdin", "-ss", seconds3 (start) },
                                       localInput (file)),
                                 { "-an", "-sn", "-vf", scale, "-pix_fmt", "bgra", "-f", "rawvideo", "-" }),
                           juce::ChildProcess::wantStdOut))
        {
            ended.store (true);
            return;
        }
        const auto frameBytes = static_cast<size_t> (width) * static_cast<size_t> (height) * 4;
        juce::HeapBlock<char> buffer (frameBytes);
        long index = 0;
        while (! threadShouldExit())
        {
            // Stay a few frames ahead of the picture on screen, no more.
            while (! threadShouldExit() && index - wanted.load() > 4)
                juce::Thread::sleep (3);

            size_t got = 0;
            while (got < frameBytes && ! threadShouldExit())
            {
                const auto n = child.readProcessOutput (buffer.get() + got, static_cast<int> (frameBytes - got));
                if (n > 0) got += static_cast<size_t> (n);
                else if (! child.isRunning()) break;
                else juce::Thread::sleep (1);
            }
            if (got < frameBytes)
                break;

            if (index >= wanted.load() - 1)   // skip frames the screen has already passed
            {
                juce::Image image (juce::Image::ARGB, width, height, false);
                {
                    const juce::Image::BitmapData data (image, juce::Image::BitmapData::writeOnly);
                    for (int y = 0; y < height; ++y)
                    {
                        auto* row = data.getLinePointer (y);
                        const auto* src = buffer.get() + static_cast<size_t> (y) * static_cast<size_t> (width) * 4;
                        for (int x = 0; x < width; ++x)
                        {
                            // FFmpeg's bgra is straight colour with alpha 255; JUCE's ARGB pixel is BGRA in memory.
                            auto* px = reinterpret_cast<juce::PixelARGB*> (row + x * data.pixelStride);
                            px->setARGB (255, static_cast<juce::uint8> (src[x * 4 + 2]), static_cast<juce::uint8> (src[x * 4 + 1]),
                                         static_cast<juce::uint8> (src[x * 4]));
                        }
                    }
                }
                std::lock_guard<std::mutex> guard (lock);
                frames[index] = image;
                while (frames.size() > 8)
                    frames.erase (frames.begin());
            }
            ++index;
        }
        child.kill();
        ended.store (true);
    }

    // ------------------------------------------------------------------------- thumbnails
    Thumbnails::Thumbnails() : juce::Thread ("Video thumbnails")
    {
        startThread (juce::Thread::Priority::low);
    }

    Thumbnails::~Thumbnails()
    {
        alive->store (false);
        signalThreadShouldExit();
        work.signal();
        stopThread (20000);
    }

    void Thumbnails::setFile (const Tools& t, const juce::File& f, int h, double a)
    {
        std::lock_guard<std::mutex> guard (lock);
        if (f == file && h == height && std::abs (a - aspect) < 1.0e-6)
            return;
        tools = t;
        file = f;
        height = std::clamp (h, 16, 512);
        aspect = a > 0.1 && a < 10.0 ? a : 16.0 / 9.0;
        cache.clear();
        queue.clear();
    }

    void Thumbnails::clear()
    {
        std::lock_guard<std::mutex> guard (lock);
        file = juce::File();
        cache.clear();
        queue.clear();
    }

    juce::Image Thumbnails::get (double seconds)
    {
        const auto key = keyOf (std::max (0.0, seconds));
        std::lock_guard<std::mutex> guard (lock);
        if (auto it = cache.find (key); it != cache.end())
            return it->second;
        if (file != juce::File())
        {
            queue.erase (std::remove (queue.begin(), queue.end(), key), queue.end());
            queue.push_back (key);
            if (queue.size() > 120)
                queue.erase (queue.begin());   // requests that scrolled away long ago
            work.signal();
        }
        return {};
    }

    void Thumbnails::run()
    {
        while (! threadShouldExit())
        {
            long key = 0;
            Tools t;
            juce::File f;
            int h = 0;
            double a = 1.0;
            {
                std::lock_guard<std::mutex> guard (lock);
                if (! queue.empty())
                {
                    key = queue.back();   // the newest request is what the user looks at now
                    queue.pop_back();
                    t = tools;
                    f = file;
                    h = height;
                    a = aspect;
                }
            }
            if (f == juce::File())
            {
                work.wait (500);
                continue;
            }
            auto image = frameAt (t, f, static_cast<double> (key) / 1000.0, static_cast<int> (std::round (h * a)));
            if (! image.isValid())
                image = juce::Image (juce::Image::ARGB, 2, 2, true);   // remember the failure: no retry loop
            {
                std::lock_guard<std::mutex> guard (lock);
                if (f != file)
                    continue;   // the file changed meanwhile
                if (cache.size() > 400)
                    cache.erase (cache.begin(), std::next (cache.begin(), 200));
                cache[key] = image;
            }
            juce::MessageManager::callAsync ([flag = alive, this]
            {
                if (flag->load() && onReady) onReady();
            });
        }
    }
}
