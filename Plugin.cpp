// Timeline Video - plugin VST3 (JUCE) qui lit une vidéo synchronisée sur la timeline de l'hôte (FL Studio).
// Principe : processBlock() lit la position du playhead de l'hôte ; l'éditeur (thread UI)
// recale la vidéo sur cette position avec un Timer.

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_video/juce_video.h>
#include <atomic>

//==============================================================================
class TimelineVideoProcessor : public juce::AudioProcessor
{
public:
    TimelineVideoProcessor()
        : AudioProcessor (BusesProperties()
                              .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                              .withOutput ("Output", juce::AudioChannelSet::stereo(), true)) {}

    // --- état partagé audio thread -> UI thread
    std::atomic<double> hostTimeSeconds { 0.0 };
    std::atomic<bool>   hostPlaying     { false };

    // --- état sauvegardé avec le projet FL
    juce::String videoPath;
    double       offsetSeconds = 0.0;   // décalage vidéo / timeline

    const juce::String getName() const override { return "Timeline Video"; }
    bool acceptsMidi() const override  { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    void prepareToPlay (double, int) override {}
    void releaseResources() override {}

    bool isBusesLayoutSupported (const BusesLayout& l) const override
    {
        return l.getMainInputChannelSet() == l.getMainOutputChannelSet()
            && ! l.getMainOutputChannelSet().isDisabled();
    }

    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override
    {
        // Le son passe tel quel (traitement en place) : on ne fait que lire le transport.
        if (auto* ph = getPlayHead())
        {
            if (auto pos = ph->getPosition())
            {
                hostPlaying.store (pos->getIsPlaying());

                if (auto t = pos->getTimeInSeconds())
                    hostTimeSeconds.store (*t);
                else if (auto s = pos->getTimeInSamples())
                    hostTimeSeconds.store ((double) *s / getSampleRate());
            }
        }
    }

    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& dest) override
    {
        juce::XmlElement xml ("TimelineVideo");
        xml.setAttribute ("path", videoPath);
        xml.setAttribute ("offset", offsetSeconds);
        copyXmlToBinary (xml, dest);
    }

    void setStateInformation (const void* data, int size) override
    {
        if (auto xml = getXmlFromBinary (data, size))
        {
            videoPath     = xml->getStringAttribute ("path");
            offsetSeconds = xml->getDoubleAttribute ("offset", 0.0);
        }
    }

private:
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TimelineVideoProcessor)
};

//==============================================================================
class TimelineVideoEditor : public juce::AudioProcessorEditor,
                            private juce::Timer
{
public:
    explicit TimelineVideoEditor (TimelineVideoProcessor& p)
        : AudioProcessorEditor (&p), proc (p)
    {
        addAndMakeVisible (video);
        addAndMakeVisible (openButton);
        addAndMakeVisible (offsetSlider);
        addAndMakeVisible (status);

        openButton.setButtonText ("Ouvrir une vidéo...");
        openButton.onClick = [this] { chooseFile(); };

        offsetSlider.setRange (-30.0, 30.0, 0.01);
        offsetSlider.setTextValueSuffix (" s");
        offsetSlider.setSliderStyle (juce::Slider::LinearHorizontal);
        offsetSlider.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 80, 22);
        offsetSlider.setValue (proc.offsetSeconds, juce::dontSendNotification);
        offsetSlider.onValueChange = [this] { proc.offsetSeconds = offsetSlider.getValue(); };

        status.setText ("Aucune vidéo chargée", juce::dontSendNotification);

        setResizable (true, true);
        setSize (640, 420);

        if (proc.videoPath.isNotEmpty())
            loadVideo (juce::File (proc.videoPath));

        startTimerHz (30);
    }

    ~TimelineVideoEditor() override { stopTimer(); }

    void resized() override
    {
        auto r = getLocalBounds().reduced (6);
        auto bottom = r.removeFromBottom (28);
        openButton.setBounds (bottom.removeFromLeft (150));
        bottom.removeFromLeft (8);
        offsetSlider.setBounds (bottom.removeFromLeft (220));
        bottom.removeFromLeft (8);
        status.setBounds (bottom);
        r.removeFromBottom (6);
        video.setBounds (r);
    }

    void paint (juce::Graphics& g) override { g.fillAll (juce::Colours::black); }

private:
    void chooseFile()
    {
        chooser = std::make_unique<juce::FileChooser> ("Choisir une vidéo", juce::File(),
                                                       "*.mp4;*.mov;*.avi;*.wmv;*.mkv");
        chooser->launchAsync (juce::FileBrowserComponent::openMode
                                  | juce::FileBrowserComponent::canSelectFiles,
                              [this] (const juce::FileChooser& fc)
                              {
                                  auto f = fc.getResult();
                                  if (f.existsAsFile())
                                  {
                                      proc.videoPath = f.getFullPathName();
                                      loadVideo (f);
                                  }
                              });
    }

    void loadVideo (const juce::File& f)
    {
        loaded = false;
        status.setText ("Chargement...", juce::dontSendNotification);

        juce::Component::SafePointer<TimelineVideoEditor> safe (this);

        video.loadAsync (juce::URL (f),
                         [safe] (const juce::URL&, juce::Result r)
                         {
                             if (safe == nullptr)
                                 return;

                             if (r.wasOk())
                             {
                                 safe->video.setAudioVolume (0.0f); // le son vient de la vidéo ? mettre 1.0f
                                 safe->loaded = true;
                                 safe->status.setText (safe->video.getVideoFile().getFileName(),
                                                       juce::dontSendNotification);
                             }
                             else
                             {
                                 safe->status.setText ("Erreur : " + r.getErrorMessage(),
                                                       juce::dontSendNotification);
                             }
                         });
    }

    void timerCallback() override
    {
        if (! loaded)
            return;

        const double target  = proc.hostTimeSeconds.load() + proc.offsetSeconds;
        const bool   playing = proc.hostPlaying.load();
        const double length  = video.getVideoDuration();

        // En dehors de la durée de la vidéo : on met en pause
        if (target < 0.0 || target > length)
        {
            if (video.isPlaying())
                video.stop();
            return;
        }

        const double current = video.getPlayPosition();

        if (playing)
        {
            if (! video.isPlaying())
            {
                video.setPlayPosition (target);
                video.play();
            }
            else if (std::abs (current - target) > 0.20)   // tolérance de dérive : 200 ms
            {
                video.setPlayPosition (target);
            }
        }
        else
        {
            if (video.isPlaying())
                video.stop();

            if (std::abs (current - target) > 0.03)        // suit le curseur à l'arrêt (scrub)
                video.setPlayPosition (target);
        }
    }

    TimelineVideoProcessor& proc;
    juce::VideoComponent video { false };   // false = pas de contrôles natifs
    juce::TextButton openButton;
    juce::Slider offsetSlider;
    juce::Label status;
    std::unique_ptr<juce::FileChooser> chooser;
    bool loaded = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TimelineVideoEditor)
};

juce::AudioProcessorEditor* TimelineVideoProcessor::createEditor()
{
    return new TimelineVideoEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new TimelineVideoProcessor();
}
