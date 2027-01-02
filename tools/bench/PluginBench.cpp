// Runs the plug-in it is linked with on made-up music, in many setups, and writes for each one
//   <dir>/<scenario>.f32   the sound that came out (all channels one after the other)
//   <dir>/results.csv      scenario, sample rate, channels, samples, latency, % of one core (at 4 GHz), longest block in µs
// PluginBench run <dir> [--only text] [--part i/n] [--sound | --speed] [--reps n] [--settle ms] [--pin id=value,id=value] [--nudge]
// --pin: these parameters have these values in every setup (dither off: its noise depends on the last bit of everything before it)
// --nudge: the last bit of every other input sample is different: how much a setup magnifies rounding (feedback, dither)
// --settle: parameters move more rarely and a worker thread gets this long to react (a plug-in that computes its filters
// in the background is only repeatable this way)
#include <juce_audio_utils/juce_audio_utils.h>
#include <st_shell/st_shell.h>
#include <fstream>
#include <iostream>
#include <map>
#if JUCE_MAC
 #include <CoreFoundation/CoreFoundation.h>
 #include <libproc.h>
 #include <unistd.h>
#endif

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

namespace
{
    void pump (double seconds)
    {
       #if JUCE_MAC
        CFRunLoopRunInMode (kCFRunLoopDefaultMode, seconds, false);
       #else
        juce::Thread::sleep ((int) (seconds * 1000.0));
       #endif
    }

    /** How much work has been done. On a Mac: processor cycles of this program (all threads), given as µs at 4 GHz, because
        a clock on the wall tells more about the mood of the machine (its clock speed doubles and halves) than about the
        code. Elsewhere: the clock on the wall. */
    struct Work
    {
        double us = 0.0;

        static Work now() noexcept
        {
           #if JUCE_MAC
            rusage_info_v4 info {};
            proc_pid_rusage (getpid(), RUSAGE_INFO_V4, reinterpret_cast<rusage_info_t*> (&info));
            return { (double) info.ri_cycles / 4000.0 };
           #else
            return { juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks()) * 1.0e6 };
           #endif
        }

        double since (Work start) const noexcept
        {
            static const double itself = []   // what looking costs
            {
                double least = 1.0e9;
                for (int i = 0; i < 2000; ++i) { const auto a = now(); least = juce::jmin (least, now().us - a.us); }
                return least;
            }();
            return juce::jmax (0.0, us - start.us - itself);
        }
    };

    struct Scenario
    {
        juce::String name;
        double rate = 48000.0;
        int block = 256;              // 0 = a new size every block
        int preset = -1;              // a factory preset
        int seed = 0;                 // > 0: every parameter at a made-up value
        bool moving = false;          // parameters move while it plays
        bool sidechain = false, mono = false;
        bool timed = false;
    };

    /** Drums, bass, chords, a voice-like tone and air, with gaps and loud parts; the same every time. */
    juce::AudioBuffer<float> music (double rate, int channels, int samples, int seed)
    {
        juce::AudioBuffer<float> b (channels, samples);
        juce::Random r (seed + 77);
        const double tau = juce::MathConstants<double>::twoPi;
        const double chords[4][3] = { { 220.0, 277.18, 329.63 }, { 196.0, 246.94, 293.66 }, { 174.61, 220.0, 261.63 }, { 164.81, 207.65, 246.94 } };
        double air[2] = {}, kickPhase = 0.0, voicePhase = 0.0;
        for (int i = 0; i < samples; ++i)
        {
            const double t = i / rate, beat = std::fmod (t, 0.5), bar = std::fmod (t, 2.0);
            const auto& chord = chords[(int) (t / 2.0) % 4];
            kickPhase += (45.0 + 110.0 * std::exp (-beat * 38.0)) / rate;
            const double kick = 0.55 * std::exp (-beat * 9.0) * std::sin (tau * kickPhase);
            const double since = std::fmod (t + 0.25, 1.0);
            const double snare = 0.3 * std::exp (-since * 18.0) * (r.nextDouble() * 2.0 - 1.0);
            const double hat = 0.09 * std::exp (-std::fmod (t, 0.125) * 70.0);
            const double bass = 0.2 * std::tanh (2.0 * std::sin (tau * chord[0] * 0.25 * t));
            voicePhase += (chord[1] * (1.0 + 0.006 * std::sin (tau * 5.3 * t) + (bar < 0.2 ? 0.03 * (bar - 0.2) : 0.0))) / rate;
            double voice = 0.0;
            for (int h = 1; h <= 9; ++h) voice += std::sin (tau * h * voicePhase) / (h * (1.0 + 0.25 * std::abs (h - 3)));
            voice *= bar < 1.5 ? 0.16 : 0.0;
            const double gain = std::fmod (t, 4.0) > 3.6 ? 0.02 : (std::fmod (t, 4.0) > 2.0 ? 1.15 : 0.6);
            for (int c = 0; c < channels; ++c)
            {
                double pad = 0.0;
                for (int n = 0; n < 3; ++n) pad += 0.05 * std::sin (tau * chord[n] * (1.0 + 0.002 * c) * t + n + c);
                const double white = r.nextDouble() * 2.0 - 1.0;
                air[c & 1] += 0.5 * (white - air[c & 1]);
                b.setSample (c, i, (float) (gain * (kick + snare + hat * (white - air[c & 1]) + bass + voice + pad + 0.004 * white)));
            }
        }
        return b;
    }

    struct Head : juce::AudioPlayHead
    {
        double rate = 48000.0;
        juce::int64 at = 0;
        juce::Optional<PositionInfo> getPosition() const override
        {
            PositionInfo p;
            p.setBpm (120.0);
            p.setTimeSignature (TimeSignature { 4, 4 });
            p.setTimeInSamples (at);
            p.setTimeInSeconds ((double) at / rate);
            p.setPpqPosition ((double) at / rate * 2.0);
            p.setPpqPositionOfLastBarStart (std::floor ((double) at / rate / 2.0) * 4.0);
            p.setIsPlaying (true);
            return p;
        }
    };

    juce::StringArray pinned;      // "id=value"

    /** Puts a pinned parameter where it belongs; false for any other parameter. */
    bool pin (juce::AudioProcessorParameter& q)
    {
        auto* r = dynamic_cast<juce::RangedAudioParameter*> (&q);
        if (r == nullptr) return false;
        for (auto& p : pinned)
            if (r->paramID == p.upToFirstOccurrenceOf ("=", false, false))
            {
                r->setValueNotifyingHost (r->convertTo0to1 (p.fromFirstOccurrenceOf ("=", false, false).getFloatValue()));
                return true;
            }
        return false;
    }

    bool staysPut (const juce::AudioProcessorParameter& p)
    {
        const auto name = p.getName (64).toLowerCase();
        const auto* id = dynamic_cast<const juce::AudioProcessorParameterWithID*> (&p);
        const auto key = id != nullptr ? id->paramID.toLowerCase() : name;
        return key == "bypass" || key == "global_bypass" || name == "bypass";
    }

    void randomise (juce::AudioProcessor& p, int seed)
    {
        juce::Random r (seed * 7919);
        for (auto* q : p.getParameters())
        {
            const float v = r.nextFloat();
            const float wild = r.nextFloat();
            if (staysPut (*q)) continue;
            if (q->isDiscrete() || q->isBoolean()) q->setValueNotifyingHost (v);
            else q->setValueNotifyingHost (wild < 0.35f ? q->getDefaultValue() : juce::jlimit (0.0f, 1.0f, q->getDefaultValue() + 0.6f * (v - 0.5f)));
        }
    }

    double settle = 0.0;
    bool nudge = false;

    struct Outcome { double percent = 0.0, longest = 0.0; int latency = 0, channels = 0, samples = 0; };

    Outcome play (const Scenario& s, const juce::File& soundFile, int reps)
    {
        Outcome out;
        const int seconds = s.timed ? 5 : 4;
        const int samples = (int) (seconds * s.rate);
        std::vector<double> best;
        juce::AudioBuffer<float> rendered;
        for (int rep = 0; rep < reps; ++rep)
        {
            std::unique_ptr<juce::AudioProcessor> p (createPluginFilter());
            auto* st = dynamic_cast<st::ProcessorBase*> (p.get());
            auto layout = p->getBusesLayout();
            for (int b = 0; b < layout.inputBuses.size(); ++b)
                layout.inputBuses.getReference (b) = b > 0 && ! s.sidechain ? juce::AudioChannelSet::disabled()
                                                   : s.mono ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::stereo();
            for (auto& b : layout.outputBuses) b = s.mono ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::stereo();
            if (! p->setBusesLayout (layout)) p->enableAllBuses();
            p->setNonRealtime (s.moving);
            Head head;
            head.rate = s.rate;
            p->setPlayHead (&head);
            const int biggest = s.block > 0 ? s.block : 1024;
            p->setRateAndBufferSizeDetails (s.rate, biggest);
            p->prepareToPlay (s.rate, biggest);
            if (s.preset >= 0 && st != nullptr) st->presets.loadPreset (s.preset);
            if (s.seed > 0) randomise (*p, s.seed);
            for (auto* q : p->getParameters()) pin (*q);
            pump (0.15);
            p->prepareToPlay (s.rate, biggest);

            const int inputs = p->getTotalNumInputChannels(), outputs = p->getTotalNumOutputChannels();
            const int channels = juce::jmax (inputs, outputs, 1);
            static std::map<std::pair<int, int>, juce::AudioBuffer<float>> written;   // made once per rate and channel count
            auto& tune = written[{ (int) s.rate, channels }];
            if (tune.getNumSamples() < samples) tune = music (s.rate, channels, 5 * (int) s.rate, 1);
            juce::AudioBuffer<float> input;
            input.makeCopyOf (tune);
            for (int c = 2; c < channels; ++c)   // the side chain: its own rhythm
                for (int i = 0; i < samples; ++i) input.setSample (c, i, input.getSample (c, i) * (std::fmod (i / s.rate, 0.75) < 0.2 ? 1.0f : 0.05f));
            if (nudge)
                for (int c = 0; c < channels; ++c)
                    for (int i = 0; i < samples; i += 2) input.setSample (c, i, std::nextafter (input.getSample (c, i), 2.0f));
            juce::AudioBuffer<float> work (channels, biggest);
            juce::MidiBuffer midi;

            // worker threads (filters, samples) finish before the music starts; always the same number of blocks
            for (int i = 0; i < 24; ++i)
            {
                work.clear();
                midi.clear();
                juce::AudioBuffer<float> quiet (work.getArrayOfWritePointers(), channels, juce::jmin (biggest, 256));
                p->processBlock (quiet, midi);
                pump (i < 12 ? 0.02 : 0.004);
            }

            rendered.setSize (outputs, samples, false, true, true);
            juce::Random sizes (s.seed + 5), move (s.seed * 31 + 9);
            const auto& params = p->getParameters();
            size_t k = 0;
            for (int at = 0; at < samples; ++k)
            {
                const int n = juce::jmin (samples - at, s.block > 0 ? s.block : 1 + sizes.nextInt (biggest));
                for (int c = 0; c < channels; ++c) work.copyFrom (c, 0, input, c, at, n);
                juce::AudioBuffer<float> block (work.getArrayOfWritePointers(), channels, n);
                head.at = at;
                midi.clear();
                if (p->acceptsMidi())
                {
                    // a drum pattern over all pads, an eighth apart, two at a time
                    const int step = (int) (s.rate / 16.0);
                    for (int hit = (at + step - 1) / step; hit * step < at + n; ++hit)
                    {
                        midi.addEvent (juce::MidiMessage::noteOn (10, 36 + (hit * 5) % 16, (juce::uint8) (60 + (hit * 37) % 67)), hit * step - at);
                        if (hit % 3 == 0) midi.addEvent (juce::MidiMessage::noteOn (10, 36 + (hit * 3 + 1) % 16, (juce::uint8) 100), hit * step - at);
                        midi.addEvent (juce::MidiMessage::noteOff (10, 36 + ((hit - 2) * 5 + 320) % 16), hit * step - at);
                    }
                }
                if (s.moving && k % (settle > 0.0 ? 24 : 3) == 0)
                    for (int m = 0; m < 3; ++m)
                    {
                        auto* q = params[move.nextInt (params.size())];
                        const float v = move.nextFloat();
                        if (! staysPut (*q) && ! pin (*q) && ! q->isDiscrete() && ! q->isBoolean()) q->setValueNotifyingHost (v);
                        if (m == 2 && settle > 0.0) pump (settle);   // a worker thread gets to finish what the move asked for
                    }
                const auto t0 = Work::now();
                p->processBlock (block, midi);
                const double us = Work::now().since (t0);
                if (k >= best.size()) best.push_back (us); else best[k] = juce::jmin (best[k], us);
                for (int c = 0; c < outputs; ++c) rendered.copyFrom (c, at, block, c, 0, n);
                at += n;
                if (s.moving && k % 16 == 0) pump (0.0);
            }
            out.latency = p->getLatencySamples();
            out.channels = outputs;
            p->releaseResources();
            p->setPlayHead (nullptr);
        }
        double sum = 0.0;
        for (auto v : best) { sum += v; out.longest = juce::jmax (out.longest, v); }
        out.percent = 100.0 * sum * 1.0e-6 / seconds;
        out.samples = samples;
        if (soundFile != juce::File())
        {
            std::ofstream f (soundFile.getFullPathName().toStdString(), std::ios::binary);
            for (int c = 0; c < rendered.getNumChannels(); ++c) f.write (reinterpret_cast<const char*> (rendered.getReadPointer (c)), (std::streamsize) sizeof (float) * samples);
        }
        return out;
    }

    std::vector<Scenario> scenarios()
    {
        std::vector<Scenario> all;
        std::unique_ptr<juce::AudioProcessor> p (createPluginFilter());
        auto* st = dynamic_cast<st::ProcessorBase*> (p.get());
        all.push_back ({ .name = "default", .timed = true });
        all.push_back ({ .name = "default 44k", .rate = 44100.0, .block = 512 });
        all.push_back ({ .name = "default 96k", .rate = 96000.0, .block = 128, .timed = true });
        if (st != nullptr)
            for (size_t i = 0; i < st->presets.getPresets().size(); ++i)
            {
                const auto& preset = st->presets.getPresets()[i];
                if (preset.isFactory) all.push_back ({ .name = "preset " + preset.name, .preset = (int) i, .timed = true });
            }
        const double rates[] = { 48000.0, 44100.0, 96000.0, 88200.0 };
        const int blocks[] = { 256, 0, 64, 480 };
        for (int i = 1; i <= 24; ++i)
            all.push_back ({ .name = "made up " + juce::String (i).paddedLeft ('0', 2), .rate = i <= 8 ? 48000.0 : rates[i % 4], .block = i <= 8 ? 256 : blocks[(i / 4) % 4],
                             .seed = i, .sidechain = i % 2 == 0, .mono = i % 7 == 0, .timed = i <= 8 });
        for (int i = 1; i <= 8; ++i)
            all.push_back ({ .name = "moving " + juce::String (i), .rate = rates[i % 4], .block = blocks[i % 4], .seed = 100 + i, .moving = true, .sidechain = i % 2 == 0 });
        return all;
    }
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
   #if JUCE_MAC
    pthread_set_qos_class_self_np (QOS_CLASS_USER_INTERACTIVE, 0);   // the fast cores, as the audio thread of a host
   #endif
    juce::StringArray args (argv + 1, argc - 1);
    const auto after = [&] (const char* flag) { const int i = args.indexOf (flag); return i >= 0 ? args[i + 1] : juce::String(); };
    if (args[0] == "list") { for (auto& s : scenarios()) std::cout << s.name << "\n"; return 0; }
    if (args[0] != "run" || args.size() < 2) { std::cout << "PluginBench list | run <dir> [--only text] [--part i/n] [--sound | --speed] [--reps n] [--settle ms] [--pin id=value,id=value] [--nudge]\n"; return 2; }
    const auto dir = juce::File::getCurrentWorkingDirectory().getChildFile (args[1]);
    dir.createDirectory();
    const bool sound = ! args.contains ("--speed"), speed = ! args.contains ("--sound");
    const int reps = juce::jmax (1, after ("--reps").isEmpty() ? 5 : after ("--reps").getIntValue());
    const auto only = after ("--only");
    if (const auto all = scenarios(); only.isNotEmpty() && std::none_of (all.begin(), all.end(), [&] (const auto& s) { return s.name.contains (only); }))
    {
        std::cout << "no scenario with \"" << only << "\" in its name; \"list\" names them\n";
        return 2;
    }
    settle = after ("--settle").getDoubleValue() * 0.001;
    nudge = args.contains ("--nudge");
    pinned.addTokens (after ("--pin"), ",", "");
    const auto part = after ("--part");
    const int partIndex = part.upToFirstOccurrenceOf ("/", false, false).getIntValue(), parts = juce::jmax (1, part.fromFirstOccurrenceOf ("/", false, false).getIntValue());
    std::ofstream csv (dir.getChildFile (speed ? juce::String ("speed.csv") : "sound" + juce::String (partIndex) + ".csv").getFullPathName().toStdString());
    csv << "scenario,rate,channels,samples,latency,percent,longest_us\n";
    int number = 0;
    for (auto& s : scenarios())
    {
        if (only.isNotEmpty() && ! s.name.contains (only)) continue;
        if (! sound && ! s.timed) continue;
        if (number++ % parts != partIndex) continue;
        const auto r = play (s, sound ? dir.getChildFile (s.name.replaceCharacters ("/\\:", "---") + ".f32") : juce::File(), speed && s.timed ? reps : 1);
        csv << s.name.replaceCharacter (',', ';') << "," << s.rate << "," << r.channels << "," << r.samples << "," << r.latency << "," << r.percent << "," << r.longest << std::endl;
        if (speed) std::cout << s.name.paddedRight (' ', 40) << juce::String (r.percent, 3) << " %   latency " << r.latency << std::endl;
    }
    return 0;
}
