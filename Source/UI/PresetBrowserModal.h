#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "PoeticLookAndFeel.h"
#include "../Core/PresetManager.h"
#include <functional>

namespace ric::ui {

// "The Library": every patch with its poem; filter by category or by any word
class PresetBrowserModal : public juce::Component,
                           private juce::ListBoxModel {
public:
    PresetBrowserModal(ric::core::PresetManager& presetManager,
                       std::function<void()> onPresetChanged)
        : presetManager_(presetManager),
          onPresetChanged_(std::move(onPresetChanged)) {
        setWantsKeyboardFocus(true);

        presetListBox_.setModel(this);
        presetListBox_.setRowHeight(46);
        presetListBox_.setOutlineThickness(0);
        addAndMakeVisible(presetListBox_);

        searchEditor_.setTextToShowWhenEmpty("search by name, category or line of verse", Palette::kFaint);
        searchEditor_.setFont(Fonts::serif(14.0f, true));
        searchEditor_.setIndents(12, 7);
        searchEditor_.onTextChange = [this]() { rebuildFilteredList(); };
        searchEditor_.onEscapeKey = [this]() { setVisible(false); };
        addAndMakeVisible(searchEditor_);

        saveNameEditor_.setTextToShowWhenEmpty("a name for it", Palette::kFaint);
        saveNameEditor_.setFont(Fonts::sans(13.0f));
        saveNameEditor_.setIndents(12, 7);
        addAndMakeVisible(saveNameEditor_);

        poemEditor_.setTextToShowWhenEmpty("a line of verse", Palette::kFaint);
        poemEditor_.setFont(Fonts::serif(13.0f, true));
        poemEditor_.setIndents(12, 7);
        addAndMakeVisible(poemEditor_);

        saveBtn_.setButtonText("Keep");
        saveBtn_.setColour(juce::TextButton::buttonOnColourId, Palette::kJade);
        saveBtn_.setToggleState(true, juce::dontSendNotification);
        saveBtn_.onClick = [this]() { saveCurrent(); };
        addAndMakeVisible(saveBtn_);

        deleteBtn_.setButtonText("Let go");
        deleteBtn_.setColour(juce::TextButton::buttonOnColourId, Palette::kCoral);
        deleteBtn_.setTooltip("Moves this patch of yours to the bin");
        deleteBtn_.onClick = [this]() {
            if (presetManager_.deleteCurrentUserPreset()) {
                rebuildFilteredList();
                if (onPresetChanged_) onPresetChanged_();
            }
        };
        addAndMakeVisible(deleteBtn_);

        renameBtn_.setButtonText("Rename");
        renameBtn_.setTooltip("Gives this patch of yours the name written on the left, and the category chosen in the list");
        renameBtn_.onClick = [this]() { renameCurrent(); };
        addAndMakeVisible(renameBtn_);

        randomBtn_.setButtonText("Random");
        randomBtn_.setTooltip("Any patch of this group");
        randomBtn_.onClick = [this]() {
            presetManager_.loadRandomPreset();
            rebuildFilteredList();
            if (onPresetChanged_) onPresetChanged_();
        };
        addAndMakeVisible(randomBtn_);

        initBtn_.setButtonText("Init");
        initBtn_.setColour(juce::TextButton::buttonOnColourId, Palette::kGold);
        initBtn_.setTooltip("Start from a blank page: a plain voice into one string, no modulation");
        initBtn_.onClick = [this]() {
            presetManager_.loadInit();
            rebuildFilteredList();
            if (onPresetChanged_) onPresetChanged_();
        };
        addAndMakeVisible(initBtn_);

        importBtn_.setButtonText("Import");
        importBtn_.onClick = [this]() { importPreset(); };
        addAndMakeVisible(importBtn_);

        exportBtn_.setButtonText("Export");
        exportBtn_.onClick = [this]() { exportPreset(); };
        addAndMakeVisible(exportBtn_);

        closeBtn_.setButtonText("Close");
        closeBtn_.onClick = [this]() { setVisible(false); };
        addAndMakeVisible(closeBtn_);

        rebuildCategories();
        rebuildFilteredList();
    }

    void openBrowser() {
        presetManager_.rescanPresets();
        rebuildCategories();
        rebuildFilteredList();
        setVisible(true);
        toFront(true);
        searchEditor_.grabKeyboardFocus();
    }

    bool keyPressed(const juce::KeyPress& key) override {
        if (key == juce::KeyPress::escapeKey) { setVisible(false); return true; }
        return false;
    }

    //==========================================================================
    void resized() override {
        cardBounds_ = getLocalBounds().withSizeKeepingCentre(std::min(860, getWidth() - 80), std::min(600, getHeight() - 60));
        auto r = cardBounds_.reduced(26, 22);
        r.removeFromTop(48);

        auto left = r.removeFromLeft(190);
        r.removeFromLeft(18);
        const int step = juce::jlimit(18, 30, (left.getHeight() - 76) / std::max(1, static_cast<int>(categoryButtons_.size())));
        int y = left.getY();
        for (auto& btn : categoryButtons_) {
            btn->setBounds(left.getX(), y, left.getWidth(), step - 3);
            y += step;
        }

        auto io = left.removeFromBottom(28);
        left.removeFromBottom(8);
        initBtn_.setBounds(left.removeFromBottom(28));
        importBtn_.setBounds(io.removeFromLeft(io.getWidth() / 2 - 4));
        io.removeFromLeft(8);
        exportBtn_.setBounds(io);

        auto top = r.removeFromTop(34);
        randomBtn_.setBounds(top.removeFromRight(84));
        top.removeFromRight(8);
        searchEditor_.setBounds(top);
        r.removeFromTop(10);

        auto bottom = r.removeFromBottom(34);
        r.removeFromBottom(10);
        presetListBox_.setBounds(r);

        closeBtn_.setBounds(bottom.removeFromRight(84));
        bottom.removeFromRight(8);
        deleteBtn_.setBounds(bottom.removeFromRight(70));
        bottom.removeFromRight(8);
        renameBtn_.setBounds(bottom.removeFromRight(76));
        bottom.removeFromRight(8);
        saveBtn_.setBounds(bottom.removeFromRight(70));
        bottom.removeFromRight(8);
        saveNameEditor_.setBounds(bottom.removeFromLeft(bottom.getWidth() * 2 / 5));
        bottom.removeFromLeft(8);
        poemEditor_.setBounds(bottom);
    }

    void paint(juce::Graphics& g) override {
        g.fillAll(juce::Colour(0xFF05060C).withAlpha(0.72f));
        const auto card = cardBounds_.toFloat();
        Draw::glow(g, card.getCentre(), card.getWidth() * 0.7f, Palette::kIris, 0.10f);
        Draw::card(g, card, 18.0f);

        auto head = cardBounds_.reduced(26, 18).removeFromTop(40);
        g.setFont(Fonts::serif(24.0f, true));
        g.setColour(Palette::kMoon);
        g.drawText("the library", head.removeFromLeft(220), juce::Justification::centredLeft);

        if (const auto* cur = presetManager_.getCurrentPreset()) {
            g.setFont(Fonts::serif(13.0f, true));
            g.setColour(Palette::kGold.withAlpha(0.9f));
            g.drawText("now playing:  " + cur->name, head, juce::Justification::centredRight);
        }
    }

    void mouseDown(const juce::MouseEvent& e) override {
        if (!cardBounds_.contains(e.getPosition())) setVisible(false);
    }

private:
    void rebuildCategories() {
        for (auto& b : categoryButtons_) removeChildComponent(b.get());
        categoryButtons_.clear();

        // Categories come from the presets themselves, so every filter shows something
        auto categories = presetManager_.getCategories();
        categories.removeString(ric::core::PresetManager::kOwn);
        int at = 1; // after "All"
        for (const char* group : { ric::core::PresetManager::kFavourites, ric::core::PresetManager::kLastUsed, ric::core::PresetManager::kOwn })
            categories.insert(at++, group);
        for (const auto& cat : categories) {
            auto btn = std::make_unique<juce::TextButton>(cat);
            btn->setColour(juce::TextButton::buttonOnColourId, Palette::kGold);
            btn->onClick = [this, cat]() {
                presetManager_.setGroup(cat); // the arrows stay in it too
                rebuildFilteredList();
            };
            addAndMakeVisible(*btn);
            categoryButtons_.push_back(std::move(btn));
        }
        if (!categories.contains(presetManager_.getGroup())) presetManager_.setGroup(ric::core::PresetManager::kEverything);
        resized();
    }

    void rebuildFilteredList() {
        filteredIndices_.clear();
        const auto query = searchEditor_.getText().trim();
        const auto& all = presetManager_.getAllPresets();
        for (const int i : presetManager_.listed(presetManager_.getGroup())) {
            const auto& p = all[static_cast<size_t>(i)];
            if (query.isEmpty() || p.name.containsIgnoreCase(query) || p.category.containsIgnoreCase(query) || p.poemLine.containsIgnoreCase(query))
                filteredIndices_.push_back(i);
        }

        for (auto& btn : categoryButtons_)
            btn->setToggleState(btn->getButtonText() == presetManager_.getGroup(), juce::dontSendNotification);

        presetListBox_.updateContent();
        presetListBox_.deselectAllRows();
        const int curIdx = presetManager_.getCurrentIndex();
        for (size_t r = 0; r < filteredIndices_.size(); ++r) {
            if (filteredIndices_[r] == curIdx) {
                presetListBox_.selectRow(static_cast<int>(r), false, true);
                break;
            }
        }

        const auto* cur = presetManager_.getCurrentPreset();
        deleteBtn_.setEnabled(cur != nullptr && !cur->isFactory);
        renameBtn_.setEnabled(deleteBtn_.isEnabled());
        repaint();
    }

    int getNumRows() override { return static_cast<int>(filteredIndices_.size()); }

    void paintListBoxItem(int rowNumber, juce::Graphics& g, int width, int height, bool rowIsSelected) override {
        if (rowNumber < 0 || rowNumber >= static_cast<int>(filteredIndices_.size())) return;
        const int presetIdx = filteredIndices_[static_cast<size_t>(rowNumber)];
        const auto& all = presetManager_.getAllPresets();
        if (presetIdx < 0 || presetIdx >= static_cast<int>(all.size())) return;
        const auto& p = all[static_cast<size_t>(presetIdx)];

        auto row = juce::Rectangle<float>(2.0f, 2.0f, static_cast<float>(width) - 4.0f, static_cast<float>(height) - 4.0f);
        if (rowIsSelected) {
            g.setColour(Palette::kGold.withAlpha(0.10f));
            g.fillRoundedRectangle(row, 10.0f);
            g.setColour(Palette::kGold.withAlpha(0.6f));
            g.drawRoundedRectangle(row, 10.0f, 1.0f);
        } else if (rowNumber % 2 == 1) {
            g.setColour(juce::Colours::white.withAlpha(0.02f));
            g.fillRoundedRectangle(row, 10.0f);
        }

        const bool starred = presetManager_.isFavourite(presetIdx);
        juce::Path star;
        star.addStar({ kStarWidth * 0.5f + 2.0f, row.getCentreY() }, 5, 3.2f, 7.0f);
        g.setColour(starred ? Palette::kGold : Palette::kFaint);
        if (starred) g.fillPath(star); else g.strokePath(star, juce::PathStrokeType(1.0f));

        auto text = row.reduced(16.0f, 5.0f).withLeft(row.getX() + kStarWidth);
        auto meta = text.removeFromRight(170.0f);
        g.setFont(Fonts::sans(14.0f, rowIsSelected));
        g.setColour(Palette::kMoon);
        g.drawText(p.name, text.removeFromTop(text.getHeight() * 0.52f), juce::Justification::bottomLeft);
        g.setFont(Fonts::serif(12.0f, true));
        g.setColour(Palette::kMist);
        g.drawText(p.poemLine, text, juce::Justification::topLeft, true);

        g.setFont(Fonts::caps(8.5f));
        g.setColour(p.isFactory ? Palette::kFaint : Palette::kJade);
        g.drawText((p.category + (p.isFactory ? "" : "  -  yours")).toUpperCase(), meta, juce::Justification::centredRight);
    }

    void listBoxItemClicked(int row, const juce::MouseEvent& e) override {
        if (e.x < kStarWidth) toggleFavourite(row);
        else loadRow(row);
    }

    // The star marks a patch without loading it
    void toggleFavourite(int row) {
        if (row < 0 || row >= static_cast<int>(filteredIndices_.size())) return;
        presetManager_.toggleFavourite(filteredIndices_[static_cast<size_t>(row)]);
        const auto top = presetListBox_.getViewport()->getViewPosition();
        rebuildFilteredList();
        presetListBox_.getViewport()->setViewPosition(top);
    }

    void loadRow(int row) {
        if (row >= 0 && row < static_cast<int>(filteredIndices_.size())) {
            presetManager_.loadPreset(filteredIndices_[static_cast<size_t>(row)]);
            const auto* cur = presetManager_.getCurrentPreset();
            deleteBtn_.setEnabled(cur != nullptr && !cur->isFactory);
            renameBtn_.setEnabled(deleteBtn_.isEnabled());
            if (onPresetChanged_) onPresetChanged_();
            repaint();
        }
    }

    void listBoxItemDoubleClicked(int row, const juce::MouseEvent& e) override {
        if (e.x < kStarWidth) return;
        loadRow(row);
        setVisible(false);
    }

    void returnKeyPressed(int lastRowSelected) override {
        loadRow(lastRowSelected);
        setVisible(false);
    }

    void saveCurrent() {
        juce::String name = saveNameEditor_.getText().trim();
        if (name.isEmpty()) {
            const auto* cur = presetManager_.getCurrentPreset();
            name = cur ? cur->name + " (variation)" : "Untitled patch";
        }
        const juce::String cat = chosenCategory("User");
        const juce::String poem = poemEditor_.getText().trim().isEmpty() ? "A patch of my own." : poemEditor_.getText().trim();
        presetManager_.saveUserPreset(name, cat, poem);
        saveNameEditor_.clear();
        poemEditor_.clear();
        rebuildCategories();
        rebuildFilteredList();
        if (onPresetChanged_) onPresetChanged_();
    }

    // The category chosen on the left, unless it's one of the groups that aren't one
    juce::String chosenCategory(const juce::String& otherwise) const {
        using PM = ric::core::PresetManager;
        const auto& g = presetManager_.getGroup();
        return g == PM::kEverything || g == PM::kFavourites || g == PM::kLastUsed || g == PM::kOwn ? otherwise : g;
    }

    void renameCurrent() {
        const auto* cur = presetManager_.getCurrentPreset();
        if (cur == nullptr || cur->isFactory) return;
        const auto name = saveNameEditor_.getText().trim();
        if (name.isEmpty()) { // first the name, then the button again
            saveNameEditor_.setText(cur->name, false);
            saveNameEditor_.grabKeyboardFocus();
            saveNameEditor_.selectAll();
            return;
        }
        if (!presetManager_.renameCurrentUserPreset(name, chosenCategory(cur->category))) {
            juce::NativeMessageBox::showAsync(juce::MessageBoxOptions().withIconType(juce::MessageBoxIconType::WarningIcon).withTitle("Not renamed")
                                                  .withMessage("Another patch already has that name.").withButton("OK").withAssociatedComponent(this), nullptr);
            return;
        }
        saveNameEditor_.clear();
        rebuildCategories();
        rebuildFilteredList();
        if (onPresetChanged_) onPresetChanged_();
    }

    void importPreset() {
        fileChooser_ = std::make_unique<juce::FileChooser>("Import a Kings into Clowns patch",
                                                           presetManager_.getUserPresetDirectory(), ric::core::PresetManager::kPresetPattern);
        juce::Component::SafePointer<PresetBrowserModal> safe(this);
        fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                  [safe](const juce::FileChooser& fc) {
                                      if (safe == nullptr) return;
                                      const auto file = fc.getResult();
                                      if (file.existsAsFile()) {
                                          safe->presetManager_.importPresetFromFile(file);
                                          safe->rebuildCategories();
                                          safe->rebuildFilteredList();
                                          if (safe->onPresetChanged_) safe->onPresetChanged_();
                                      }
                                  });
    }

    void exportPreset() {
        const auto* cur = presetManager_.getCurrentPreset();
        const juce::String defaultName = juce::File::createLegalFileName(cur ? cur->name : "Patch") + ric::core::PresetManager::kPresetExtension;
        fileChooser_ = std::make_unique<juce::FileChooser>("Export this patch",
                                                           presetManager_.getUserPresetDirectory().getChildFile(defaultName),
                                                           ric::core::PresetManager::kPresetPattern);
        juce::Component::SafePointer<PresetBrowserModal> safe(this);
        fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                                      | juce::FileBrowserComponent::warnAboutOverwriting,
                                  [safe](const juce::FileChooser& fc) {
                                      if (safe == nullptr) return;
                                      const auto file = fc.getResult();
                                      if (file == juce::File{}) return;
                                      const auto* c = safe->presetManager_.getCurrentPreset();
                                      safe->presetManager_.savePresetToFile(file,
                                                                           c ? c->name : file.getFileNameWithoutExtension(),
                                                                           c ? c->category : "User",
                                                                           c ? c->poemLine : "Exported patch.");
                                  });
    }

    ric::core::PresetManager& presetManager_;
    std::function<void()> onPresetChanged_;
    static constexpr int kStarWidth = 30;
    std::vector<int> filteredIndices_;

    juce::Rectangle<int> cardBounds_;
    std::vector<std::unique_ptr<juce::TextButton>> categoryButtons_;
    juce::ListBox presetListBox_;
    juce::TextEditor searchEditor_;
    juce::TextEditor saveNameEditor_;
    juce::TextEditor poemEditor_;
    juce::TextButton saveBtn_;
    juce::TextButton deleteBtn_;
    juce::TextButton renameBtn_;
    juce::TextButton randomBtn_;
    juce::TextButton initBtn_;
    juce::TextButton importBtn_;
    juce::TextButton exportBtn_;
    juce::TextButton closeBtn_;
    std::unique_ptr<juce::FileChooser> fileChooser_;
};

} // namespace ric::ui
