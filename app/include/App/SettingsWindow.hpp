/**
 * @file SettingsWindow.hpp
 * @brief Settings editor for menus and reusable actions.
 */

#pragma once

#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QSpinBox>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QWidget>

#include <vector>

#include "App/App.hpp"
#include "App/Action.hpp"
#include "App/ActionItems/Cancel.hpp"
#include "App/Menu.hpp"
#include "App/Theme.hpp"

namespace Application
{
/**
 * @brief Non-modal editor for the shared action library and wheel menus.
 *
 * The window edits a working copy rather than mutating the live runtime
 * objects directly. On save, the working copy is exported back to `App`,
 * validated, written to JSON, and then applied to the active launcher state.
 */
class SettingsWindow : public QWidget
{
    Q_OBJECT

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;

public:
    explicit SettingsWindow(QWidget *parent = nullptr);

    /// @brief Initializes the editor with a fresh working copy of runtime data.
    void loadWorkingCopy(const AppConfig &appConfig, const std::vector<Action> &actions, const std::vector<Menu> &menus);
    /// @brief Exports the edited working copy back to the caller.
    void exportWorkingCopy(AppConfig &appConfig, std::vector<Action> &actions, std::vector<Menu> &menus) const;

signals:
    /// @brief Emitted after the local working copy passes UI-level validation.
    void saveRequested();
    /// @brief Emitted when the settings window is closed (pause/resume hook).
    void windowClosed();

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    /// @brief Tracks which top-level entity is currently shown in the right pane.
    enum class SelectionKind
    {
        None,
        Menu,
        Action
    };

    void refreshLists();
    void refreshMenuList();
    void refreshActionList();
    void applyMenuListFilter();
    void applyActionListFilter();
    void refreshEditors();
    void refreshMenuEditor();
    void refreshActionEditor();
    void refreshSlotList();
    void refreshGlobalRiceEditor();
    void refreshMenuRiceEditor();
    void syncGlobalRiceFromUi();
    void syncMenuRiceFromUi();
    void updateRiceControlEnabledState();
    [[nodiscard]] RiceSettings riceFromGlobalUi() const;
    [[nodiscard]] RiceOverrides riceOverridesFromMenuUi() const;
    void refreshActionItemList();
    void refreshActionSummary();
    void refreshActionIconPreview();
    void refreshSlotActionCombo();
    /// @brief Builds an independent detail editor into @p host for one action item.
    void populateActionItemDetail(QWidget *host, int itemIndex);
    /// @brief Updates the row label and sequence summary after an item edit.
    void touchActionItemPresentation(int itemIndex);
    /// @brief Shows/hides open action-item detail hosts.
    /// When @p scrollToActive is true, scrolls the active expanded row into view.
    void syncActionItemExpansion(bool scrollToActive = false);
    /// @brief Remaps expanded-row indices after a move or removal.
    void remapExpandedActionItems(int from, int to);
    void setCurrentActionItemIndex(int index);
    void syncActionItemRowSelection();
    void ensureActionItemRowVisible(int index);
    [[nodiscard]] int actionItemRowCount() const;
    [[nodiscard]] QWidget *actionItemRowWidget(int index) const;
    /// @brief Safe lookup for the working-copy item under the selected action.
    [[nodiscard]] ActionItem *actionItemAt(int itemIndex);
    void updateKeystrokeButtonText();
    /// @brief Applies a chord from LL capture or Qt recording; (0,0) cancels.
    void finishTriggerRecording(int newMod, int newVk);
    QString describeActionItem(const ActionItem *item) const;
    QString launchPresetDisplayName(const std::string &presetId) const;
    QString launchPresetTarget(const std::string &presetId) const;
    QString keyDisplayName(int vk) const;
    void setSelectedMenu(int index);
    void setSelectedAction(int index);
    int currentMenuIndex() const;
    int currentActionIndex() const;
    int currentActionItemIndex() const;
    void deleteActionReferences(const std::string &actionId);
    void clearMenuReferences(const std::string &menuId);
    std::string makeUniqueActionId(const QString &seed) const;
    std::string makeUniqueMenuId(const QString &seed) const;
    bool validateWorkingCopy(QString &errorMessage) const;

    AppConfig m_appConfig;
    /// @brief Working-copy action library edited by the settings UI.
    std::vector<Action> m_actions;
    /// @brief Working-copy menus edited by the settings UI.
    std::vector<Menu> m_menus;
    bool m_isRefreshing{false};
    SelectionKind m_selectionKind{SelectionKind::None};
    bool m_isRecordingKeystroke{false};

    QLineEdit *m_menuSearchEdit{nullptr};
    QListWidget *m_menuList{nullptr};
    QLineEdit *m_actionSearchEdit{nullptr};
    QListWidget *m_actionList{nullptr};
    QStackedWidget *m_editorStack{nullptr};

    QWidget *m_emptyEditor{nullptr};
    QWidget *m_menuEditor{nullptr};
    QWidget *m_actionEditor{nullptr};

    QGroupBox *m_globalGroup{nullptr};
    QCheckBox *m_darkModeCheck{nullptr};
    QCheckBox *m_startInTrayCheck{nullptr};
    QComboBox *m_gameMouseCaptureCombo{nullptr};
    QLineEdit *m_themeOverlayEdit{nullptr};
    QPushButton *m_browseThemeOverlayButton{nullptr};
    QPushButton *m_clearThemeOverlayButton{nullptr};
    QDoubleSpinBox *m_radiusFractionSpin{nullptr};
    QCheckBox *m_radiusFixedCheck{nullptr};
    QSpinBox *m_radiusPxSpin{nullptr};
    QDoubleSpinBox *m_startAngleSpin{nullptr};
    QDoubleSpinBox *m_deadzoneFractionSpin{nullptr};
    QCheckBox *m_deadzoneFixedCheck{nullptr};
    QSpinBox *m_deadzonePxSpin{nullptr};
    QDoubleSpinBox *m_mouseOpenOffsetXSpin{nullptr};
    QDoubleSpinBox *m_mouseOpenOffsetYSpin{nullptr};

    QPushButton *m_keystrokeRecordButton{nullptr};
    QPushButton *m_keystrokeClearButton{nullptr};

    QLineEdit *m_menuNameEdit{nullptr};
    QCheckBox *m_executeOnReleaseCheck{nullptr};
    QCheckBox *m_useLowLevelHookCheck{nullptr};
    QCheckBox *m_exitOnActionCheck{nullptr};
    QCheckBox *m_centerMouseOnOpenCheck{nullptr};
    QCheckBox *m_restoreMouseOnCloseCheck{nullptr};
    QCheckBox *m_deferUntilExitCheck{nullptr};
    QCheckBox *m_overrideRadiusCheck{nullptr};
    QDoubleSpinBox *m_menuRadiusFractionSpin{nullptr};
    QCheckBox *m_menuRadiusFixedCheck{nullptr};
    QSpinBox *m_menuRadiusPxSpin{nullptr};
    QCheckBox *m_overrideStartAngleCheck{nullptr};
    QDoubleSpinBox *m_menuStartAngleSpin{nullptr};
    QCheckBox *m_overrideDeadzoneCheck{nullptr};
    QDoubleSpinBox *m_menuDeadzoneFractionSpin{nullptr};
    QCheckBox *m_menuDeadzoneFixedCheck{nullptr};
    QSpinBox *m_menuDeadzonePxSpin{nullptr};
    QCheckBox *m_overrideMouseOpenOffsetCheck{nullptr};
    QDoubleSpinBox *m_menuMouseOpenOffsetXSpin{nullptr};
    QDoubleSpinBox *m_menuMouseOpenOffsetYSpin{nullptr};
    QListWidget *m_slotList{nullptr};
    QComboBox *m_slotActionCombo{nullptr};

    QLineEdit *m_actionNameEdit{nullptr};
    QLineEdit *m_actionIconEdit{nullptr};
    QPushButton *m_browseActionIconButton{nullptr};
    QPushButton *m_clearActionIconButton{nullptr};
    QLabel *m_actionIconPreview{nullptr};
    QSpinBox *m_actionChannelSpin{nullptr};
    QLabel *m_actionChannelHelpLabel{nullptr};
    /// @brief Scrollable column of expandable action-item rows with inline editors.
    QScrollArea *m_actionItemScroll{nullptr};
    QWidget *m_actionItemListHost{nullptr};
    QVBoxLayout *m_actionItemListLayout{nullptr};
    int m_currentActionItemIndex{-1};
    /// @brief Item indices whose detail hosts are currently expanded.
    QSet<int> m_expandedActionItemIndices;
    QComboBox *m_newItemTypeCombo{nullptr};
    QLabel *m_actionSequenceLabel{nullptr};
};

} // namespace Application
