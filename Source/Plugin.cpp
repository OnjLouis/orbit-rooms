#include <juce_audio_utils/juce_audio_utils.h>

#include "ControlHelp.h"
#include "Engine.h"
#include "KeyboardChoice.h"
#include "NumericSlider.h"
#include "ReviewTextEditor.h"

namespace orbit
{
namespace
{
using State = juce::AudioProcessorValueTreeState;
using String = juce::String;
constexpr auto stateId = "OrbitRoomsState";
constexpr auto programKey = "factoryProgram";
constexpr auto motionRevisionKey = "motionRevision";

template <std::size_t N>
juce::StringArray names(const std::array<const char*, N>& source)
{
    juce::StringArray result;
    for (auto* name : source)
        result.add(name);
    return result;
}

juce::StringArray choiceNames(std::size_t index)
{
    if (index == motion) return names(motionNames);
    if (index == listening) return names(listeningNames);
    if (index == room) return names(roomNames);
    if (index == placement) return names(placementNames);
    if (index == timing) return names(timingNames);
    if (index == cycle) return names(cycleNames);
    if (index == extraCurve) return names(extraCurveNames);
    return {};
}

String format(const Parameter& definition, float value)
{
    const auto signedUnit = definition.minimum < 0;
    const auto sign = signedUnit && value < 0 ? "minus " : signedUnit && value > 0 ? "plus " : "";
    const auto number = String(signedUnit ? std::abs(value) : value, definition.decimals);
    return String(sign) + number + " " + definition.unit;
}

State::ParameterLayout makeParameters()
{
    State::ParameterLayout layout;
    for (std::size_t i = 0; i < parameters.size(); ++i)
    {
        const auto& def = parameters[i];
        const juce::ParameterID id { def.id, i < legacyControlCount ? 1 : i < timing ? 2 : 3 };
        const auto choices = choiceNames(i);
        if (! choices.isEmpty())
        {
            layout.add(std::make_unique<juce::AudioParameterChoice>(id, def.name, choices, static_cast<int>(def.initial)));
            continue;
        }
        auto attributes = juce::AudioParameterFloatAttributes()
            .withLabel(def.unit)
            .withStringFromValueFunction([def](float value, int) { return format(def, value); })
            .withValueFromStringFunction([](const String& text) {
                const auto trimmed = text.trim();
                if (trimmed.startsWithIgnoreCase("minus "))
                    return -trimmed.substring(6).getFloatValue();
                return trimmed.startsWithIgnoreCase("plus ") ? trimmed.substring(5).getFloatValue()
                                                              : trimmed.getFloatValue();
            });
        layout.add(std::make_unique<juce::AudioParameterFloat>(
            id, def.name, juce::NormalisableRange<float>(def.minimum, def.maximum, def.step),
            def.initial, attributes));
    }
    return layout;
}

void context(juce::Component& control, const String& name, const String& help)
{
    control.setName(name);
    control.setTitle(name);
    control.setHelpText(help);
    if (auto* tooltip = dynamic_cast<juce::SettableTooltipClient*>(&control))
        tooltip->setTooltip(help);
    control.getProperties().set(scbridge::explicitHelpProperty, help);
    control.setWantsKeyboardFocus(true);
}
} // namespace

class Processor final : public juce::AudioProcessor
{
public:
    Processor()
        : AudioProcessor(BusesProperties().withInput("Input", juce::AudioChannelSet::stereo(), true)
                                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
          state(*this, nullptr, stateId, makeParameters())
    {
        for (std::size_t i = 0; i < parameters.size(); ++i)
            raw[i] = state.getRawParameterValue(parameters[i].id);
    }

    const String getName() const override { return "Orbit Rooms"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;
    double getTailLengthSeconds() const override { return 8.5; }

    bool isBusesLayoutSupported(const BusesLayout& layout) const override
    {
        const auto in = layout.getMainInputChannelSet();
        const auto out = layout.getMainOutputChannelSet();
        return (in == juce::AudioChannelSet::mono() &&
                (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo())) ||
               (in == juce::AudioChannelSet::stereo() && out == juce::AudioChannelSet::stereo());
    }

    void prepareToPlay(double rate, int) override { engine.prepare(rate); }
    void releaseResources() override { engine.reset(); }
    void reset() override { engine.reset(); }

    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
    {
        juce::ScopedNoDenormals noDenormals;
        Values values;
        for (std::size_t i = 0; i < values.size(); ++i)
            values[i] = raw[i]->load(std::memory_order_relaxed);
        engine.set(values);
        if (std::lround(values[timing]) == hostMode)
            if (auto* head = getPlayHead())
                if (const auto clock = head->getPosition())
                {
                    const auto missing = std::numeric_limits<double>::quiet_NaN();
                    engine.setTransport(clock->getBpm().orFallback(0.0),
                                        clock->getIsPlaying() ? clock->getPpqPosition().orFallback(missing) : missing);
                }
        auto* left = buffer.getWritePointer(0);
        auto* right = getTotalNumOutputChannels() == 2 ? buffer.getWritePointer(1) : nullptr;
        const bool stereoInput = getTotalNumInputChannels() == 2;
        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const float inputLeft = left[i];
            const float inputRight = stereoInput ? right[i] : inputLeft;
            const auto frame = engine.process(inputLeft, inputRight);
            if (right != nullptr)
            {
                left[i] = frame.left;
                right[i] = frame.right;
            }
            else
            {
                left[i] = .5f * (frame.left + frame.right);
            }
        }
    }

    int getNumPrograms() override { return static_cast<int>(presets.size()); }
    int getCurrentProgram() override { return selected.load(); }
    void setCurrentProgram(int index) override
    {
        if (! juce::isPositiveAndBelow(index, getNumPrograms()))
            return;
        const auto& preset = presets[static_cast<std::size_t>(index)];
        for (std::size_t i = 0; i < parameters.size(); ++i)
        {
            auto* parameter = state.getParameter(parameters[i].id);
            parameter->setValueNotifyingHost(parameter->convertTo0to1(preset.values[i]));
        }
        selected.store(index);
        updateHostDisplay(ChangeDetails().withProgramChanged(true));
    }
    const String getProgramName(int index) override
    {
        return juce::isPositiveAndBelow(index, getNumPrograms()) ? presets[static_cast<std::size_t>(index)].name : "";
    }
    void changeProgramName(int, const String&) override {}

    void getStateInformation(juce::MemoryBlock& bytes) override
    {
        auto snapshot = state.copyState();
        snapshot.setProperty(programKey, getCurrentProgram(), nullptr);
        snapshot.setProperty(motionRevisionKey, 1, nullptr);
        if (const auto xml = snapshot.createXml())
            copyXmlToBinary(*xml, bytes);
    }
    void setStateInformation(const void* bytes, int length) override
    {
        const auto xml = getXmlFromBinary(bytes, length);
        if (xml == nullptr || ! xml->hasTagName(stateId))
            return;
        auto snapshot = juce::ValueTree::fromXml(*xml);
        const auto index = static_cast<int>(snapshot.getProperty(programKey, 0));
        // A 0.1 project omits the new controls. Restore their defaults even if
        // this instance was previously playing a fixed-position preset.
        for (std::size_t i = legacyControlCount; i < parameters.size(); ++i)
        {
            const auto& definition = parameters[i];
            if (snapshot.getChildWithProperty("id", definition.id).isValid())
                continue;
            juce::ValueTree parameter("PARAM");
            parameter.setProperty("id", definition.id, nullptr);
            parameter.setProperty("value", definition.initial, nullptr);
            snapshot.appendChild(parameter, nullptr);
        }
        // Extra curves ignored Still before 1.0. Keep those saved effects moving.
        if (! snapshot.hasProperty(motionRevisionKey))
        {
            const auto mode = snapshot.getChildWithProperty("id", parameters[placement].id);
            auto path = snapshot.getChildWithProperty("id", parameters[motion].id);
            if (path.isValid() && static_cast<int>(mode.getProperty("value")) == extraCurvePlacement &&
                static_cast<int>(path.getProperty("value")) == stillMotion)
                path.setProperty("value", circularMotion, nullptr);
        }
        state.replaceState(snapshot);
        selected.store(juce::jlimit(0, getNumPrograms() - 1, index));
    }

    State state;

private:
    Engine engine;
    std::array<std::atomic<float>*, controlCount> raw {};
    std::atomic<int> selected { 0 };
};

class Editor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit Editor(Processor& instance) : AudioProcessorEditor(instance), processor(instance)
    {
        setTitle("Orbit Rooms");
        setFocusContainerType(FocusContainerType::keyboardFocusContainer);
        setWantsKeyboardFocus(true);

        context(preset, "Preset", "Choose a factory preset. This replaces the current parameter values.");
        for (int i = 0; i < processor.getNumPrograms(); ++i)
            preset.addItem(processor.getProgramName(i), i + 1);
        preset.onChange = [this] { processor.setCurrentProgram(preset.getSelectedItemIndex()); };
        preset.setExplicitFocusOrder(1);
        addAndMakeVisible(preset);

        context(page, "Control page", "Choose Motion, Room or Placement. Placement also contains timing controls. The controls match the corresponding page on a Kontrol keyboard.");
        page.addItem("Motion", 1);
        page.addItem("Room", 2);
        page.addItem("Placement", 3);
        page.setSelectedId(1, juce::dontSendNotification);
        page.onChange = [this] { showPage(); };
        page.setExplicitFocusOrder(2);
        addAndMakeVisible(page);

        help.setButtonText("Help");
        context(help, "Help", "Open the keyboard guide. Press F1 over any control for help specific to that control.");
        help.setExplicitFocusOrder(11);
        help.onClick = [this] { openHelp(nullptr); };
        addAndMakeVisible(help);

        for (std::size_t i = 0; i < parameters.size(); ++i)
        {
            const auto& def = parameters[i];
            labels[i].setText(def.name, juce::dontSendNotification);
            labels[i].setAccessible(false);
            addChildComponent(labels[i]);

            const auto items = choiceNames(i);
            if (! items.isEmpty())
            {
                auto choice = std::make_unique<scbridge::KeyboardChoice>();
                choice->addItemList(items, 1);
                choiceAttachments[i] = std::make_unique<State::ComboBoxAttachment>(processor.state, def.id, *choice);
                choices[i] = std::move(choice);
            }
            else
            {
                auto slider = std::make_unique<scbridge::NumericSlider>();
                slider->setSliderStyle(juce::Slider::LinearHorizontal);
                slider->configureValueField(112);
                slider->setRange(def.minimum, def.maximum, def.step);
                slider->setNumDecimalPlacesToDisplay(def.decimals);
                auto* parameter = processor.state.getParameter(def.id);
                sliderAttachments[i] = std::make_unique<State::SliderAttachment>(processor.state, def.id, *slider);
                slider->onStepStart = [parameter] { parameter->beginChangeGesture(); };
                slider->onStepEnd = [parameter] { parameter->endChangeGesture(); };
                slider->setTextValueSuffix(" " + String(def.unit));
                if (def.minimum < 0)
                {
                    slider->textFromValueFunction = [def](double value) { return format(def, static_cast<float>(value)); };
                    slider->updateText();
                }
                sliders[i] = std::move(slider);
            }

            auto& control = controlAt(i);
            context(control, def.name, def.help);
            control.setExplicitFocusOrder(3 + static_cast<int>(i % columns));
            addChildComponent(control);
        }

        review.setName("Parameter help");
        review.setTitle("Parameter help");
        review.setExplicitFocusOrder(1);
        review.onEscapeKey = [this] { closeHelp(); };
        addChildComponent(review);
        close.setButtonText("Close");
        context(close, "Close help", "Close help and return to the previous control.");
        close.setExplicitFocusOrder(2);
        close.onClick = [this] { closeHelp(); };
        addChildComponent(close);

        setSize(694, 440);
        showPage();
        timerCallback();
        startTimerHz(10);
    }

    ~Editor() override { stopTimer(); }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(findColour(juce::ResizableWindow::backgroundColourId));
    }

    void resized() override
    {
        auto rows = getLocalBounds().reduced(14);
        auto navigation = rows.removeFromTop(34);
        preset.setBounds(navigation.removeFromLeft(280));
        navigation.removeFromLeft(10);
        page.setBounds(navigation.removeFromLeft(164));
        help.setBounds(navigation.removeFromRight(84));
        rows.removeFromTop(12);
        const auto first = firstControlOnPage();
        for (std::size_t i = first; i < first + columns && i < parameters.size(); ++i)
        {
            auto row = rows.removeFromTop(44).reduced(0, 5);
            labels[i].setBounds(row.removeFromLeft(148));
            controlAt(i).setBounds(row);
        }
        auto helpArea = getLocalBounds().reduced(14);
        close.setBounds(helpArea.removeFromBottom(34).removeFromRight(100));
        review.setBounds(helpArea.reduced(0, 6));
    }

    bool keyPressed(const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::escapeKey && review.isVisible())
        {
            closeHelp();
            return true;
        }
        if (key.getKeyCode() != juce::KeyPress::F1Key)
            return false;
        if (! review.isVisible())
            openHelp(juce::Component::getCurrentlyFocusedComponent());
        return true;
    }

private:
    static constexpr std::size_t columns = 8;

    std::size_t firstControlOnPage() const
    {
        return static_cast<std::size_t>(juce::jmax(0, page.getSelectedItemIndex())) * columns;
    }

    juce::Component& controlAt(std::size_t index)
    {
        if (choices[index] != nullptr)
            return *choices[index];
        return *sliders[index];
    }

    void showPage()
    {
        const auto first = firstControlOnPage();
        const auto editing = review.isVisible();
        for (std::size_t i = 0; i < labels.size(); ++i)
        {
            const auto visible = ! editing && i >= first && i < first + columns;
            labels[i].setVisible(visible);
            controlAt(i).setVisible(visible);
        }
        resized();
    }

    void openHelp(juce::Component* focused)
    {
        if (review.isVisible())
            return;
        if (focused == nullptr || ! isParentOf(focused))
            focused = &help;
        restoreFocus = focused;
        auto* withHelp = focused;
        while (withHelp->getParentComponent() != nullptr && withHelp != this &&
               ! withHelp->getProperties().contains(scbridge::explicitHelpProperty))
            withHelp = withHelp->getParentComponent();
        String explanation;
        if (withHelp != this && withHelp != &help)
            explanation = withHelp->getName() + "\n\n" + scbridge::contextHelp(*withHelp) + "\n\n";
        explanation += "Keyboard controls\n\nTab and Shift+Tab move between controls. Arrow keys change a value. "
                       "Page Up and Page Down step more quickly. Home and End go to the limits. "
                       "On a slider, Enter opens numeric entry. Enter confirms the value, and Escape cancels. "
                       "F1 opens help for the focused control. Escape closes this help.";
        review.setText(explanation, false);
        review.moveCaretToTop(false);
        review.setVisible(true);
        close.setVisible(true);
        preset.setVisible(false);
        page.setVisible(false);
        help.setVisible(false);
        showPage();
        review.grabKeyboardFocus();
    }

    void closeHelp()
    {
        if (! review.isVisible())
            return;
        review.setVisible(false);
        close.setVisible(false);
        preset.setVisible(true);
        page.setVisible(true);
        help.setVisible(true);
        showPage();
        if (auto* control = restoreFocus.getComponent(); control != nullptr && control->isShowing())
            control->grabKeyboardFocus();
        else
            help.grabKeyboardFocus();
    }

    void timerCallback() override
    {
        if (preset.getSelectedItemIndex() != processor.getCurrentProgram())
            preset.setSelectedItemIndex(processor.getCurrentProgram(), juce::dontSendNotification);
    }

    Processor& processor;
    scbridge::KeyboardChoice preset, page;
    juce::TextButton help, close;
    scbridge::ReviewTextEditor review;
    juce::Component::SafePointer<juce::Component> restoreFocus;
    std::array<juce::Label, controlCount> labels;
    std::array<std::unique_ptr<scbridge::NumericSlider>, controlCount> sliders;
    std::array<std::unique_ptr<scbridge::KeyboardChoice>, controlCount> choices;
    std::array<std::unique_ptr<State::SliderAttachment>, controlCount> sliderAttachments;
    std::array<std::unique_ptr<State::ComboBoxAttachment>, controlCount> choiceAttachments;
};

juce::AudioProcessorEditor* Processor::createEditor() { return new Editor(*this); }
} // namespace orbit

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new orbit::Processor; }
