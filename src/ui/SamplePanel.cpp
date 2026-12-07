#include "SamplePanel.h"
#include "../sample/SamplePeak.h"

#include <cheebow/audio/ui/Popups.h>

#include <utility>

using namespace fxtend;

namespace fxui
{

namespace
{
    constexpr int slotRowHeight = 28;
    constexpr int thumbnailColumns = 160;

    // The settings shown directly in the main view; the rest are under Advanced > Sample.
    constexpr const char* quickFields[] = { "mode", "trimStart", "trimEnd", "reverse", "pitch", "level" };

    const SampleField* findField (const juce::String& id)
    {
        for (const auto& field : getSampleLayerFields())
            if (id == field.id)
                return &field;

        return nullptr;
    }

    juce::String shortened (const juce::String& name, int maxLength)
    {
        return name.length() <= maxLength ? name : name.substring (0, maxLength - 1) + juce::String::fromUTF8 ("\xe2\x80\xa6");
    }

    /** Sets a parameter as one gesture, as a click on a control would. */
    void setAsGesture (juce::AudioProcessorValueTreeState& state, const juce::String& id, float value)
    {
        if (auto* parameter = state.getParameter (id))
        {
            parameter->beginChangeGesture();
            parameter->setValueNotifyingHost (parameter->convertTo0to1 (value));
            parameter->endChangeGesture();
        }
    }

    constexpr float fineDragScale = 0.1f;       // Shift-drag: a tenth of the movement
}

//==============================================================================

SamplePanel::Thumbnail::~Thumbnail()
{
    endDrag();          // closed during a drag: the host must not be left with a gesture that never ends
}

void SamplePanel::Thumbnail::endDrag()
{
    if (std::exchange (dragging, false) && attachment != nullptr)
        attachment->endGesture();
}

void SamplePanel::Thumbnail::setAnchorParameter (juce::RangedAudioParameter* parameter)
{
    endDrag();          // a drag on the slot shown before ends there; it goes no further
    attachment.reset();
    anchor = 1.0f;

    if (parameter != nullptr)
    {
        attachment = std::make_unique<juce::ParameterAttachment> (*parameter, [this] (float value)
        {
            if (! juce::exactlyEqual (value, anchor))
            {
                anchor = value;
                repaint();
            }
        });

        attachment->sendInitialUpdate();
    }

    repaint();
}

void SamplePanel::Thumbnail::setWaveform (std::vector<float> newPeaks)
{
    peaks = std::move (newPeaks);
    repaint();
}

void SamplePanel::Thumbnail::setView (float newTrimStart, float newTrimEnd, bool isReversed, bool isAnchorUsed)
{
    trimStart = newTrimStart;
    trimEnd = newTrimEnd;
    reversed = isReversed;
    anchorUsed = isAnchorUsed;
    repaint();
}

float SamplePanel::Thumbnail::positionAt (float x) const noexcept
{
    return juce::jlimit (0.0f, 1.0f, x / juce::jmax (1.0f, (float) getWidth()));
}

float SamplePanel::Thumbnail::xOf (float position) const noexcept
{
    return juce::jlimit (1.0f, (float) getWidth() - 1.0f, position * (float) getWidth());
}

void SamplePanel::Thumbnail::paint (juce::Graphics& g)
{
    const auto area = getLocalBounds().toFloat();
    g.setColour (Colours::control.withAlpha (0.6f));
    g.fillRoundedRectangle (area, 3.0f);

    if (peaks.empty())
        return;

    auto* theme = dynamic_cast<Theme*> (&getLookAndFeel());
    const auto accent = theme != nullptr ? theme->getAccent() : Colours::text;
    const float columnWidth = area.getWidth() / (float) peaks.size();
    const float visibleStart = juce::jlimit (0.0f, 1.0f, trimStart);
    const float visibleEnd = juce::jlimit (visibleStart, 1.0f, trimEnd);

    for (size_t column = 0; column < peaks.size(); ++column)
    {
        const float position = ((float) column + 0.5f) / (float) peaks.size();
        const float height = juce::jmax (1.0f, peaks[column] * (area.getHeight() - 4.0f));
        const bool used = position >= visibleStart && position <= visibleEnd;

        g.setColour (used ? accent : Colours::dimText.withAlpha (0.35f));
        g.fillRect (area.getX() + (float) column * columnWidth, area.getCentreY() - height * 0.5f, columnWidth + 0.3f, height);
    }

    if (reversed)
    {
        g.setColour (Colours::text);
        g.setFont (font (10.0f, true));
        g.drawText ("REV", area.reduced (4.0f, 2.0f), juce::Justification::topRight);
    }

    // The anchor: a line with a small handle at the top. Bright only where it
    // takes effect (One-shot, Align End, strictly inside the trim).
    if (attachment != nullptr)
    {
        const bool effective = anchorUsed && anchor > visibleStart && anchor < visibleEnd;
        const float x = xOf (anchor);
        const auto colour = effective ? Colours::text : Colours::dimText.withAlpha (anchorUsed ? 0.8f : 0.4f);

        g.setColour (colour);
        g.fillRect (x - 0.75f, area.getY(), 1.5f, area.getHeight());

        juce::Path handle;
        handle.addTriangle (x - 4.5f, area.getY(), x + 4.5f, area.getY(), x, area.getY() + 6.0f);
        g.fillPath (handle);
    }
}

void SamplePanel::Thumbnail::mouseDown (const juce::MouseEvent& event)
{
    if (attachment == nullptr || peaks.empty())
        return;

    dragging = true;
    dragStartAnchor = anchor;
    attachment->beginGesture();

    if (! event.mods.isShiftDown())
        attachment->setValueAsPartOfGesture (positionAt ((float) event.x));
}

void SamplePanel::Thumbnail::mouseDrag (const juce::MouseEvent& event)
{
    if (! dragging)
        return;

    const float value = event.mods.isShiftDown()
                            ? dragStartAnchor + fineDragScale * (float) event.getDistanceFromDragStartX() / juce::jmax (1.0f, (float) getWidth())
                            : positionAt ((float) event.x);

    attachment->setValueAsPartOfGesture (juce::jlimit (0.0f, 1.0f, value));
}

void SamplePanel::Thumbnail::mouseUp (const juce::MouseEvent&)
{
    endDrag();
}

void SamplePanel::Thumbnail::mouseDoubleClick (const juce::MouseEvent&)
{
    if (attachment != nullptr && ! peaks.empty())
        attachment->setValueAsCompleteGesture (1.0f);       // the end of the file: no anchor
}

void SamplePanel::Thumbnail::mouseMove (const juce::MouseEvent&)
{
    setMouseCursor (attachment != nullptr && ! peaks.empty() ? juce::MouseCursor::LeftRightResizeCursor
                                                             : juce::MouseCursor::NormalCursor);
}

void SamplePanel::SlotButton::setState (bool holdsSampleNow, bool isSelected)
{
    if (holdsSampleNow != holdsSample || isSelected != selected)
    {
        holdsSample = holdsSampleNow;
        selected = isSelected;
        repaint();
    }
}

void SamplePanel::SlotButton::paintButton (juce::Graphics& g, bool highlighted, bool down)
{
    auto* theme = dynamic_cast<Theme*> (&getLookAndFeel());
    const auto accent = theme != nullptr ? theme->getAccent() : Colours::text;
    const auto bounds = getLocalBounds().toFloat().reduced (0.5f);

    auto fill = holdsSample ? accent : Colours::control;

    if (down)
        fill = fill.brighter (0.2f);
    else if (highlighted)
        fill = fill.brighter (0.08f);

    g.setColour (fill);
    g.fillRoundedRectangle (bounds, 7.0f);

    if (selected)
    {
        g.setColour (Colours::text);
        g.drawRoundedRectangle (bounds.reduced (0.5f), 7.0f, 1.5f);
    }

    g.setColour (holdsSample ? Colours::background : (selected ? Colours::text : Colours::dimText));
    g.setFont (font (13.0f));
    g.drawFittedText (getButtonText(), getLocalBounds().reduced (6, 0), juce::Justification::centred, 1, 0.8f);
}

void SamplePanel::SlotButton::mouseDown (const juce::MouseEvent& event)
{
    if (event.mods.isPopupMenu())
    {
        if (onMenu)
            onMenu();

        return;
    }

    juce::TextButton::mouseDown (event);
}

void SamplePanel::SlotButton::mouseDrag (const juce::MouseEvent& event)
{
    if (! event.mods.isPopupMenu())
        juce::TextButton::mouseDrag (event);
}

void SamplePanel::SlotButton::mouseUp (const juce::MouseEvent& event)
{
    if (! event.mods.isPopupMenu())
        juce::TextButton::mouseUp (event);
}

SamplePanel::SamplePanel (FXtendAudioProcessor& processorToUse) : processor (processorToUse)
{
    for (int i = 0; i < numSampleLayers; ++i)
    {
        auto& button = slotButtons[(size_t) i];

        button.onClick = [this, i]
        {
            const bool wasSelected = i == selectedSlot;
            selectSlot (i);

            // An empty slot is a "load" button; clicking the slot that is
            // already selected asks for a file to put in its place.
            const auto info = processor.getSampleInfo (i);

            if (wasSelected || info.ref.isEmpty())
                chooseFile (i);
        };

        button.onMenu = [this, i] { showSlotMenu (i); };
        addAndMakeVisible (button);

        auto& toggle = slotToggles[(size_t) i];
        toggle.setTooltip ("Sample " + juce::String (i + 1) + " on / off");
        toggle.onStateChange = [this, i]
        {
            // Also fires when the mouse merely moves over the button.
            const bool isOn = slotToggles[(size_t) i].getToggleState();

            if (isOn != shownToggleStates[(size_t) i])
            {
                shownToggleStates[(size_t) i] = isOn;
                shownRevision = -1;
            }
        };
        addAndMakeVisible (toggle);

        if (const auto* onField = findField ("on"))
            toggleAttachments[(size_t) i] = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (
                processor.getParameters(), ParamIDs::sampleLayer (i, *onField), toggle);
    }

    loadButton.onClick = [this] { chooseFile (selectedSlot); };
    clearButton.onClick = [this] { processor.clearSample (selectedSlot); };
    peakButton.onClick = [this] { anchorToPeak(); };
    loadButton.setTooltip ("Load a WAV or AIFF into the selected slot (or drop files onto a slot)");
    peakButton.setTooltip ("Finds the loudest point of the trimmed sample and sets the Anchor there.\n"
                           "Also switches this slot to One-shot with Align End: the peak lands on the\n"
                           "layer's end (the Body End by default) and the rest plays on after it.");
    addAndMakeVisible (loadButton);
    addAndMakeVisible (clearButton);
    addAndMakeVisible (peakButton);

    thumbnail.setTooltip ("Anchor (One-shot, Align End): drag to set the point that lands on the layer's end.\n"
                          "Shift-drag for fine moves; double-click to go back to the end (no anchor).");
    addAndMakeVisible (thumbnail);

    statusLabel.setFont (font (12.5f));
    statusLabel.setJustificationType (juce::Justification::centredLeft);
    statusLabel.setMinimumHorizontalScale (0.7f);
    addAndMakeVisible (statusLabel);

    rebuildControls();
    refresh();
    startTimerHz (10);
}

SamplePanel::~SamplePanel() = default;

int SamplePanel::getPreferredHeight() noexcept
{
    return 6 + slotRowHeight + 4 + fieldRowHeight + 4;
}

void SamplePanel::selectSlot (int slot)
{
    if (slot == selectedSlot)
        return;

    selectedSlot = slot;
    rebuildControls();
    shownRevision = -1;
    refresh();

    if (onSlotSelected)
        onSlotSelected (slot);
}

void SamplePanel::rebuildControls()
{
    controls.clear();

    for (const char* id : quickFields)
    {
        if (const auto* field = findField (id))
        {
            controls.push_back (std::make_unique<FieldControl> (processor.getParameters(),
                                                                FieldControl::describe (*field, ParamIDs::sampleLayer (selectedSlot, *field))));
            addAndMakeVisible (*controls.back());
        }
    }

    const auto* anchorField = findField ("anchor");
    thumbnail.setAnchorParameter (anchorField != nullptr ? processor.getParameters().getParameter (ParamIDs::sampleLayer (selectedSlot, *anchorField))
                                                         : nullptr);
    shownAnchor = -1.0f;        // the timer brings the view up to date
    resized();
}

void SamplePanel::refresh()
{
    for (int i = 0; i < numSampleLayers; ++i)
    {
        const auto info = processor.getSampleInfo (i);
        juce::String text = "+ Load WAV";

        if (info.missing)
            text = "Missing: " + shortened (info.ref.name, 10);
        else if (info.loaded)
            text = shortened (info.ref.name, 17);

        auto& button = slotButtons[(size_t) i];
        button.setButtonText (text);
        button.setState (! info.ref.isEmpty(), i == selectedSlot);
        button.setTooltip (info.ref.isEmpty() ? juce::String ("Sample slot ") + juce::String (i + 1) + " - click to load"
                                              : info.ref.name + "\n" + info.ref.originalPath
                                                    + "\nClick again, or drop a file here, to replace it"
                                                      "\nRight-click for Clear and more");
        button.setAlpha (slotToggles[(size_t) i].getToggleState() || info.ref.isEmpty() ? 1.0f : 0.45f);
        slotToggles[(size_t) i].setVisible (! info.ref.isEmpty());     // nothing to switch off in an empty slot
    }

    const auto info = processor.getSampleInfo (selectedSlot);
    juce::String status;
    auto colour = Colours::dimText;

    if (info.missing)
    {
        status = "Missing sample - Load to re-link";
        colour = Colours::danger;
    }
    else if (! info.loaded)
    {
        status = "Drop a WAV or AIFF here";
    }
    else
    {
        status = juce::String (info.seconds, 2) + " s";

        if (info.stretchMode)
        {
            status << "  x" << juce::String (info.stretchRatio, 2);

            if (info.stretchExtreme)
            {
                status << "  extreme stretch";
                colour = Colours::warning;
            }
            else if (! info.stretchReady)
            {
                status << "  stretching...";
                colour = Colours::warning;
            }
        }
        else if (info.headCutSeconds > 0.0)
        {
            status << "  head cut " << juce::String (info.headCutSeconds, 2) << " s";
            colour = Colours::warning;
        }
    }

    statusLabel.setText (status, juce::dontSendNotification);
    statusLabel.setColour (juce::Label::textColourId, colour);
    clearButton.setEnabled (! info.ref.isEmpty());
    peakButton.setEnabled (info.loaded);
    loadButton.setButtonText (info.ref.isEmpty() ? "Load..." : "Replace...");

    if (info.loaded && ! slotToggles[(size_t) selectedSlot].getToggleState())
        statusLabel.setText ("Off  -  " + status, juce::dontSendNotification);

    const bool usable = info.loaded;

    for (auto& control : controls)
        control->setRelevant (usable);

    rebuildThumbnail();
}

void SamplePanel::rebuildThumbnail()
{
    std::vector<float> peaks;

    if (const auto data = processor.getSampleData (selectedSlot))
    {
        const int frames = data->getNumFrames();
        peaks.assign ((size_t) thumbnailColumns, 0.0f);

        for (int column = 0; column < thumbnailColumns && frames > 0; ++column)
        {
            const int from = (int) ((juce::int64) column * frames / thumbnailColumns);
            const int count = juce::jmax (1, (int) ((juce::int64) (column + 1) * frames / thumbnailColumns) - from);
            peaks[(size_t) column] = juce::jmin (1.0f, data->audio.getMagnitude (from, juce::jmin (count, frames - from)));
        }
    }

    thumbnail.setWaveform (std::move (peaks));
}

void SamplePanel::timerCallback()
{
    const auto patch = processor.getCurrentPatch();
    const auto& params = patch.samples[(size_t) selectedSlot];

    if (processor.getSampleRevision() != shownRevision)
    {
        shownRevision = processor.getSampleRevision();
        refresh();
    }

    // The anchor itself comes through the thumbnail's attachment; this is what it depends on.
    const bool anchorUsed = params.getMode() == SampleMode::oneShot && params.isEndAligned();

    if (! juce::exactlyEqual (params.trimStart, shownTrimStart) || ! juce::exactlyEqual (params.trimEnd, shownTrimEnd)
        || params.isReversed() != shownReverse || anchorUsed != shownAnchorUsed || ! juce::exactlyEqual (params.anchor, shownAnchor))
    {
        shownTrimStart = params.trimStart;
        shownTrimEnd = params.trimEnd;
        shownReverse = params.isReversed();
        shownAnchorUsed = anchorUsed;
        shownAnchor = params.anchor;
        thumbnail.setView (shownTrimStart, shownTrimEnd, shownReverse, shownAnchorUsed);
    }
}

void SamplePanel::anchorToPeak()
{
    const auto data = processor.getSampleData (selectedSlot);

    if (data == nullptr)
        return;

    const auto params = processor.getCurrentPatch().samples[(size_t) selectedSlot];
    const auto peak = findSamplePeak (data->audio, data->sampleRate, params.trimStart, params.trimEnd);

    if (! peak.has_value())
    {
        if (onMessage)
            onMessage ("No peak to find: the trimmed part of the sample is silent.", false);

        return;
    }

    auto& state = processor.getParameters();

    if (const auto* field = findField ("anchor"))
        setAsGesture (state, ParamIDs::sampleLayer (selectedSlot, *field), (float) *peak);

    if (const auto* field = findField ("mode"))
        setAsGesture (state, ParamIDs::sampleLayer (selectedSlot, *field), (float) (int) SampleMode::oneShot);

    if (const auto* field = findField ("align"))
        setAsGesture (state, ParamIDs::sampleLayer (selectedSlot, *field), 1.0f);
}

//==============================================================================

void SamplePanel::chooseFile (int slot)
{
    chooser = std::make_unique<juce::FileChooser> ("Load a sample into slot " + juce::String (slot + 1),
                                                   juce::File(), "*.wav;*.aif;*.aiff");

    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safeThis = juce::Component::SafePointer<SamplePanel> (this), slot] (const juce::FileChooser& finished)
                          {
                              const auto file = finished.getResult();

                              if (safeThis != nullptr && file != juce::File())
                                  safeThis->loadFiles ({ file.getFullPathName() }, slot);
                          });
}

void SamplePanel::showSlotMenu (int slot)
{
    selectSlot (slot);

    const auto info = processor.getSampleInfo (slot);
    const bool filled = ! info.ref.isEmpty();
    const bool on = slotToggles[(size_t) slot].getToggleState();
    const auto safeThis = juce::Component::SafePointer<SamplePanel> (this);

    juce::PopupMenu menu;
    menu.addSectionHeader ("Slot " + juce::String (slot + 1) + (filled ? "  -  " + shortened (info.ref.name, 28) : juce::String()));

    menu.addItem (filled ? "Replace..." : "Load...", [safeThis, slot]
    {
        if (safeThis != nullptr)
            safeThis->chooseFile (slot);
    });

    menu.addItem (on ? "Turn Off" : "Turn On", filled, false, [safeThis, slot, on]
    {
        if (safeThis != nullptr)
            safeThis->slotToggles[(size_t) slot].setToggleState (! on, juce::sendNotificationSync);
    });

    menu.addSeparator();

    menu.addItem ("Clear", filled, false, [safeThis, slot]
    {
        if (safeThis != nullptr)
            safeThis->processor.clearSample (slot);
    });

    bool anyFilled = false;

    for (int i = 0; i < numSampleLayers; ++i)
        anyFilled = anyFilled || ! processor.getSampleInfo (i).ref.isEmpty();

    menu.addItem ("Clear All Slots", anyFilled, false, [safeThis]
    {
        if (safeThis != nullptr)
            for (int i = 0; i < numSampleLayers; ++i)
                safeThis->processor.clearSample (i);
    });

    kit::showMenu (std::move (menu), *this, nullptr, juce::PopupMenu::Options().withTargetComponent (slotButtons[(size_t) slot]));
}

void SamplePanel::loadFiles (const juce::StringArray& files, int firstSlot)
{
    int slot = firstSlot;

    for (const auto& path : files)
    {
        if (slot >= numSampleLayers)
        {
            if (onMessage)
                onMessage ("There are only " + juce::String (numSampleLayers) + " sample slots; the remaining files were not loaded.", true);

            break;
        }

        const auto result = processor.loadSample (slot, juce::File (path));

        if (result.failed())
        {
            if (onMessage)
                onMessage (result.getErrorMessage(), true);

            continue;
        }

        ++slot;
    }

    if (slot > firstSlot)
        selectSlot (firstSlot);

    shownRevision = -1;
}

int SamplePanel::slotAt (int x, int y) const
{
    for (int i = 0; i < numSampleLayers; ++i)
        if (slotButtons[(size_t) i].getBounds().contains (x, y))
            return i;

    return -1;
}

bool SamplePanel::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& path : files)
        if (SampleManager::hasSupportedExtension (juce::File (path)))
            return true;

    return false;
}

void SamplePanel::fileDragEnter (const juce::StringArray& files, int x, int y)
{
    fileDragMove (files, x, y);
}

void SamplePanel::fileDragMove (const juce::StringArray&, int x, int y)
{
    const int over = slotAt (x, y);
    const int target = over >= 0 ? over : selectedSlot;

    if (target != dragTargetSlot)
    {
        dragTargetSlot = target;
        repaint();
    }
}

void SamplePanel::fileDragExit (const juce::StringArray&)
{
    dragTargetSlot = -1;
    repaint();
}

void SamplePanel::filesDropped (const juce::StringArray& files, int x, int y)
{
    const int over = slotAt (x, y);
    dragTargetSlot = -1;
    repaint();

    juce::StringArray audioFiles;

    for (const auto& path : files)
        if (SampleManager::hasSupportedExtension (juce::File (path)))
            audioFiles.add (path);

    loadFiles (audioFiles, over >= 0 ? over : selectedSlot);
}

//==============================================================================

void SamplePanel::paint (juce::Graphics& g)
{
    paintPanel (g, getLocalBounds().toFloat());

    g.setFont (font (10.5f, true));
    g.setColour (Colours::dimText);
    g.drawText ("SAMPLE", 10, 6, fieldTitleWidth - 10, slotRowHeight, juce::Justification::centredLeft);
    g.drawText ("SLOT " + juce::String (selectedSlot + 1), 10, 6 + slotRowHeight + 4, fieldTitleWidth - 10, fieldRowHeight,
                juce::Justification::centredLeft);

    if (dragTargetSlot >= 0)
    {
        auto* theme = dynamic_cast<Theme*> (&getLookAndFeel());
        g.setColour (theme != nullptr ? theme->getAccent() : Colours::text);
        g.drawRoundedRectangle (slotButtons[(size_t) dragTargetSlot].getBounds().toFloat().expanded (2.0f), 5.0f, 2.0f);
    }
}

void SamplePanel::resized()
{
    auto bounds = getLocalBounds().reduced (6, 0);
    bounds.removeFromTop (6);

    auto slotRow = bounds.removeFromTop (slotRowHeight);
    slotRow.removeFromLeft (fieldTitleWidth - 6);

    for (size_t i = 0; i < slotButtons.size(); ++i)
    {
        auto cell = slotRow.removeFromLeft (124).reduced (2, 0);
        slotToggles[i].setBounds (cell.removeFromLeft (36));      // the series switch
        slotButtons[i].setBounds (cell);
    }

    slotRow.removeFromLeft (6);
    loadButton.setBounds (slotRow.removeFromLeft (84).reduced (2, 0));
    clearButton.setBounds (slotRow.removeFromLeft (56).reduced (2, 0));
    peakButton.setBounds (slotRow.removeFromLeft (52).reduced (2, 0));
    slotRow.removeFromLeft (8);
    statusLabel.setBounds (slotRow);

    bounds.removeFromTop (4);
    auto controlRow = bounds.removeFromTop (fieldRowHeight);
    controlRow.removeFromLeft (fieldTitleWidth - 6);
    const int cellWidth = controlRow.getWidth() / fieldColumns;

    for (auto& control : controls)
        control->setBounds (controlRow.removeFromLeft (cellWidth));

    thumbnail.setBounds (controlRow.reduced (4, 5));
}

} // namespace fxui
