/***

    Olive - Non-Linear Video Editor
    Copyright (C) 2019  Olive Team

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <http://www.gnu.org/licenses/>.

***/

#include "effectcontrols.h"

#include <QVBoxLayout>
#include <QResizeEvent>
#include <QScrollBar>
#include <QScrollArea>
#include <QPushButton>
#include <QSpacerItem>
#include <QLabel>
#include <QVBoxLayout>
#include <QIcon>
#include <QApplication>
#include <QDialog>
#include <QLineEdit>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QScreen>
#include <QKeyEvent>
#include <QRegularExpression>

#include "panels/panels.h"
#include "effects/effect.h"
#include "effects/transition.h"
#include "timeline/clip.h"
#include "ui/collapsiblewidget.h"
#include "timeline/sequence.h"
#include "undo/undo.h"
#include "undo/undostack.h"
#include "panels/project.h"
#include "panels/timeline.h"
#include "panels/viewer.h"
#include "panels/grapheditor.h"
#include "ui/viewerwidget.h"
#include "ui/menuhelper.h"
#include "ui/icons.h"
#include "project/clipboard.h"
#include "global/config.h"
#include "ui/timelineheader.h"
#include "ui/keyframeview.h"
#include "ui/resizablescrollbar.h"
#include "global/debug.h"
#include "ui/menu.h"
#include "ui/fluidmotion.h"
#include "ui/smoothmotion.h"
#include "ui/styling.h"

EffectControls::EffectControls(QWidget *parent) :
  Panel(parent),
  zoom(1)
{
  setup_ui();
  Retranslate();

  Clear(false);

  headers->viewer = panel_sequence_viewer;
  headers->snapping = false;

  effects_area->parent_widget = scrollArea;
  effects_area->keyframe_area = keyframeView;
  effects_area->header = headers;
  keyframeView->header = headers;

  connect(headers, &TimelineHeader::wheel_zoom, this, [this](double factor, int anchor_x) {
    keyframeView->zoom_by(factor, anchor_x);
  });
  connect(keyframeView, SIGNAL(wheel_event_signal(QWheelEvent*)), effects_area, SLOT(receive_wheel_event(QWheelEvent*)));
  connect(horizontalScrollBar, SIGNAL(valueChanged(int)), headers, SLOT(set_scroll(int)));
  connect(horizontalScrollBar, SIGNAL(resize_move(double)), keyframeView, SLOT(resize_move(double)));
  connect(horizontalScrollBar, SIGNAL(valueChanged(int)), keyframeView, SLOT(set_x_scroll(int)));
  connect(verticalScrollBar, SIGNAL(valueChanged(int)), keyframeView, SLOT(set_y_scroll(int)));
  connect(verticalScrollBar, SIGNAL(valueChanged(int)), scrollArea->verticalScrollBar(), SLOT(setValue(int)));
  connect(scrollArea->verticalScrollBar(), SIGNAL(valueChanged(int)), verticalScrollBar, SLOT(setValue(int)));
}

EffectControls::~EffectControls()
{
  Clear(true);
}

bool EffectControls::keyframe_focus() {
  return headers->hasFocus() || keyframeView->hasFocus()
      || (olive::CurrentConfig.hover_focus
          && (headers->underMouse() || keyframeView->underMouse()));
}

void EffectControls::set_zoom(bool in) {
  if (keyframeView != nullptr) {
    keyframeView->zoom_by(in ? 2.0 : 0.5, keyframeView->width() / 2);
  } else {
    zoom *= (in) ? 2 : 0.5;
    update_keyframes();
    if (olive::ActiveSequence != nullptr) {
      scroll_to_frame(olive::ActiveSequence->playhead);
    }
  }
}

void EffectControls::menu_select(QAction* q) {
  ComboAction* ca = new ComboAction();
  for (int i=0;i<selected_clips_.size();i++) {
    Clip* c = selected_clips_.at(i);
    if ((c->track() < 0) == (effect_menu_subtype == EFFECT_TYPE_VIDEO)) {
      const EffectMeta* meta = reinterpret_cast<const EffectMeta*>(q->data().value<quintptr>());
      if (effect_menu_type == EFFECT_TYPE_TRANSITION) {
        if (c->opening_transition == nullptr) {
          ca->append(new AddTransitionCommand(c,
                                              nullptr,
                                              nullptr,
                                              meta,
                                              olive::CurrentConfig.default_transition_length));
        }
        if (c->closing_transition == nullptr) {
          ca->append(new AddTransitionCommand(nullptr,
                                              c,
                                              nullptr,
                                              meta,
                                              olive::CurrentConfig.default_transition_length));
        }
      } else {
        ca->append(new AddEffectCommand(c, nullptr, meta));
      }
    }
  }
  olive::UndoStack.push(ca);
  if (effect_menu_type == EFFECT_TYPE_TRANSITION) {
    update_ui(true);
  } else {
    Reload();
    update_effect_ui();
  }
}

void EffectControls::update_keyframes() {
  for (int i=0;i<open_effects_.size();i++) {
    EffectUI* ui = open_effects_.at(i);
    ui->UpdateFromEffect();
  }

  headers->update_zoom(zoom);
  keyframeView->update();
}

void EffectControls::delete_selected_keyframes() {
  keyframeView->delete_selected_keyframes();
}

void EffectControls::copy_selected_keyframes(bool cut) {
  keyframeView->copy_selected_keyframes(cut);
}

void EffectControls::paste_keyframes() {
  keyframeView->paste_keyframes();
}

void EffectControls::copy(bool del) {
  bool cleared = false;

  ComboAction* ca = nullptr;
  if (del) {
    ca = new ComboAction();
  }

  for (int i=0;i<open_effects_.size();i++) {
    if (open_effects_.at(i)->IsSelected()) {
      Effect* e = open_effects_.at(i)->GetEffect();

      if (e->meta->type == EFFECT_TYPE_EFFECT) {

        if (!cleared) {
          clear_clipboard();
          cleared = true;
          clipboard_type = CLIPBOARD_TYPE_EFFECT;
        }

        clipboard.append(e->copy(nullptr));

        if (del) {

          DeleteEffect(ca, e);

        }

      }
    }
  }

  if (del) {
    if (ca->hasActions()) {
      olive::UndoStack.push(ca);
    } else {
      delete ca;
    }
  }
}

void EffectControls::scroll_to_frame(long frame) {
  scroll_to_frame_internal(horizontalScrollBar, frame - keyframeView->visible_in, zoom, keyframeView->width());
}

void EffectControls::cut() {
  copy(true);
}

/**
 * Small floating effect picker with a search box. Replaces the old cascading menu.
 */
class EffectPickerDialog : public QDialog {
public:
  EffectPickerDialog(int type, int subtype, QWidget* parent) : QDialog(parent), selected_(nullptr) {
    if (type == EFFECT_TYPE_TRANSITION) setWindowTitle(tr("Add Transition"));
    else setWindowTitle(tr("Add Effect"));
    setModal(true);
    resize(380, 500);

    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(8);

    search_ = new QLineEdit(this);
    search_->setPlaceholderText(tr("Search effects..."));
    search_->setClearButtonEnabled(true);
    layout->addWidget(search_);

    tree_ = new QTreeWidget(this);
    tree_->setHeaderHidden(true);
    tree_->setRootIsDecorated(true);
    tree_->setUniformRowHeights(true);
    tree_->setSelectionMode(QAbstractItemView::SingleSelection);
    layout->addWidget(tree_);

    QLabel* hint = new QLabel(tr("Double-click or press Enter to add"), this);
    hint->setAlignment(Qt::AlignCenter);
    QPalette hint_palette = hint->palette();
    hint_palette.setColor(QPalette::WindowText, olive::styling::CurrentTheme().disabled_text);
    hint->setPalette(hint_palette);
    layout->addWidget(hint);

    // group effects by category, sorted by name
    QMap<QString, QList<const EffectMeta*> > groups;
    QList<const EffectMeta*> uncategorized;
    for (int i = 0; i < effects.size(); i++) {
      const EffectMeta& em = effects.at(i);
      if (em.type != type || em.subtype != subtype) continue;
      if (em.category.isEmpty()) uncategorized.append(&em);
      else groups[em.category].append(&em);
    }

    for (int i = 0; i < uncategorized.size(); i++) {
      const EffectMeta* em = uncategorized.at(i);
      add_effect_item(tree_->invisibleRootItem(), em);
    }

    for (QMap<QString, QList<const EffectMeta*> >::iterator it = groups.begin(); it != groups.end(); ++it) {
      QTreeWidgetItem* category_item = new QTreeWidgetItem(tree_);
      category_item->setText(0, it.key());
      category_item->setFlags(category_item->flags() & ~Qt::ItemIsSelectable);
      QFont f = category_item->font(0);
      f.setBold(true);
      category_item->setFont(0, f);
      for (int i = 0; i < it.value().size(); i++) {
        add_effect_item(category_item, it.value().at(i));
      }
    }

    tree_->expandAll();

    connect(search_, &QLineEdit::textChanged, this, [this](const QString& text) { filter(text); });
    connect(search_, &QLineEdit::returnPressed, this, [this]() { accept_current(); });
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item, int) {
      if ((item->flags() & Qt::ItemIsSelectable) && item->data(0, Qt::UserRole).isValid()) {
        selected_ = reinterpret_cast<const EffectMeta*>(item->data(0, Qt::UserRole).value<quintptr>());
        accept();
      }
    });

    search_->setFocus();
  }

  const EffectMeta* selected() const { return selected_; }

protected:
  void keyPressEvent(QKeyEvent* event) override {
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
      accept_current();
      return;
    }
    QDialog::keyPressEvent(event);
  }

private:
  void add_effect_item(QTreeWidgetItem* parent, const EffectMeta* em) {
    QTreeWidgetItem* item = new QTreeWidgetItem(parent);
    item->setText(0, em->name);
    item->setData(0, Qt::UserRole, QVariant::fromValue(reinterpret_cast<quintptr>(em)));
    if (!em->tooltip.isEmpty()) item->setToolTip(0, em->tooltip);
    item->setData(0, Qt::UserRole + 1, (em->name + " " + em->category + " " + em->tooltip).toLower());
  }

  void accept_current() {
    QTreeWidgetItem* item = tree_->currentItem();
    if (item != nullptr && item->isHidden()) item = nullptr;
    if (item == nullptr || !item->data(0, Qt::UserRole).isValid()) {
      // pick the first visible effect when nothing is selected
      item = first_visible_effect(tree_->invisibleRootItem());
    }
    if (item != nullptr && item->data(0, Qt::UserRole).isValid()) {
      selected_ = reinterpret_cast<const EffectMeta*>(item->data(0, Qt::UserRole).value<quintptr>());
      accept();
    }
  }

  QTreeWidgetItem* first_visible_effect(QTreeWidgetItem* parent) {
    for (int i = 0; i < parent->childCount(); i++) {
      QTreeWidgetItem* child = parent->child(i);
      if (child->isHidden()) continue;
      if (child->data(0, Qt::UserRole).isValid()) return child;
      QTreeWidgetItem* found = first_visible_effect(child);
      if (found != nullptr) return found;
    }
    return nullptr;
  }

  void filter(const QString& text) {
    const QString query = text.trimmed().toLower();
    QStringList words = query.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
    for (int i = 0; i < tree_->topLevelItemCount(); i++) {
      filter_item(tree_->topLevelItem(i), words);
    }
    if (!words.isEmpty()) tree_->expandAll();
  }

  bool filter_item(QTreeWidgetItem* item, const QStringList& words) {
    if (item->data(0, Qt::UserRole).isValid()) {
      // leaf effect item
      const QString haystack = item->data(0, Qt::UserRole + 1).toString();
      bool match = true;
      for (int i = 0; i < words.size(); i++) {
        if (!haystack.contains(words.at(i))) {
          match = false;
          break;
        }
      }
      item->setHidden(!match);
      return match;
    }

    bool any = false;
    for (int i = 0; i < item->childCount(); i++) {
      if (filter_item(item->child(i), words)) any = true;
    }
    // keep an empty category visible only when there is no search query
    item->setHidden(!any && !words.isEmpty());
    return any;
  }

  QLineEdit* search_;
  QTreeWidget* tree_;
  const EffectMeta* selected_;
};

void EffectControls::show_effect_menu(int type, int subtype) {
  effect_menu_type = type;
  effect_menu_subtype = subtype;

  effects_loaded.lock();
  EffectPickerDialog dialog(type, subtype, this);
  effects_loaded.unlock();

  QPoint pos = QCursor::pos();
  QScreen* screen = QGuiApplication::screenAt(pos);
  if (screen == nullptr) screen = QGuiApplication::primaryScreen();
  if (screen != nullptr) {
    const QRect g = screen->availableGeometry();
    const int x = qBound(g.left(), pos.x(), qMax(g.left(), g.right() - dialog.width()));
    const int y = qBound(g.top(), pos.y(), qMax(g.top(), g.bottom() - dialog.height()));
    dialog.move(x, y);
  } else {
    dialog.move(pos);
  }

  if (dialog.exec() == QDialog::Accepted && dialog.selected() != nullptr) {
    QAction action(this);
    action.setData(reinterpret_cast<quintptr>(dialog.selected()));
    menu_select(&action);
  }
}

void EffectControls::Clear(bool clear_cache) {
  // clear existing clips
  deselect_all_effects(nullptr);

  for (int i=0;i<open_effects_.size();i++) {
    delete open_effects_.at(i);
  }
  open_effects_.clear();
  keyframeView->SetEffects(open_effects_);

  olive::ui::FluidMotion::Hide(vcontainer);
  olive::ui::FluidMotion::Hide(acontainer);
  olive::ui::FluidMotion::Show(emptyHint);
  olive::ui::FluidMotion::Hide(headers);
  keyframeView->setEnabled(false);

  if (clear_cache) {
    selected_clips_.clear();
  }

  UpdateTitle();
}

bool EffectControls::IsEffectSelected(Effect *e)
{
  for (int i=0;i<open_effects_.size();i++) {
    if (open_effects_.at(i)->GetEffect() == e && open_effects_.at(i)->IsSelected()) {
      return true;
    }
  }
  return false;
}

void EffectControls::deselect_all_effects(QWidget* sender) {

  for (int i=0;i<open_effects_.size();i++) {
    if (open_effects_.at(i) != sender) {
      open_effects_.at(i)->header_click(false, false);
    }
  }

  if (panel_sequence_viewer != nullptr) {
    panel_sequence_viewer->viewer_widget->update();
  }
}

void EffectControls::open_effect(QVBoxLayout* layout, Effect* e) {
  EffectUI* container = new EffectUI(e);

  connect(container, SIGNAL(CutRequested()), this, SLOT(cut()));
  connect(container, SIGNAL(CopyRequested()), this, SLOT(copy()));
  connect(container, SIGNAL(deselect_others(QWidget*)), this, SLOT(deselect_all_effects(QWidget*)));

  open_effects_.append(container);

  layout->insertWidget(layout->count() - 1, container);
  container->hide();
  olive::ui::FluidMotion::Show(container, 210, 6.0);
}

void EffectControls::UpdateTitle() {
  if (selected_clips_.isEmpty()) {
    setWindowTitle(panel_name + tr("(none)"));
  } else {
    setWindowTitle(panel_name + selected_clips_.first()->name());
  }
}

void EffectControls::setup_ui() {
  QWidget* contents = new QWidget(this);

  QHBoxLayout* hlayout = new QHBoxLayout(contents);
  hlayout->setSpacing(0);
  hlayout->setMargin(0);

  splitter = new QSplitter();
  splitter->setOrientation(Qt::Horizontal);
  splitter->setChildrenCollapsible(false);

  scrollArea = new QScrollArea();
  scrollArea->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Expanding);
  scrollArea->setFrameShape(QFrame::NoFrame);
  scrollArea->setFrameShadow(QFrame::Plain);
  scrollArea->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
  scrollArea->setWidgetResizable(true);

  QWidget* scrollAreaWidgetContents = new QWidget();

  QHBoxLayout* scrollAreaLayout = new QHBoxLayout(scrollAreaWidgetContents);
  scrollAreaLayout->setSpacing(0);
  scrollAreaLayout->setMargin(0);

  effects_area = new EffectsArea();
  effects_area->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(effects_area, SIGNAL(customContextMenuRequested(const QPoint &)), this, SLOT(effects_area_context_menu()));

  QVBoxLayout* effects_area_layout = new QVBoxLayout(effects_area);
  effects_area_layout->setSpacing(0);
  effects_area_layout->setMargin(0);

  vcontainer = new QWidget();
  QVBoxLayout* vcontainerLayout = new QVBoxLayout(vcontainer);
  vcontainerLayout->setSpacing(0);
  vcontainerLayout->setMargin(0);

  QWidget* veHeader = new QWidget();
  veHeader->setObjectName(QStringLiteral("veHeader"));

  QHBoxLayout* veHeaderLayout = new QHBoxLayout(veHeader);
  veHeaderLayout->setContentsMargins(8, 4, 8, 4);
  veHeaderLayout->setSpacing(6);

  QIcon add_effect_icon = olive::icon::CreateIconFromSVG(":/icons/add-effect.svg", false);
  QIcon add_transition_icon = olive::icon::CreateIconFromSVG(":/icons/add-transition.svg", false);

  QFont font;
  font.setPointSize(9);
  font.setBold(true);

  lblVideoEffects = new QLabel();
  lblVideoEffects->setObjectName(QStringLiteral("effectsSectionLabel"));
  lblVideoEffects->setFont(font);
  veHeaderLayout->addWidget(lblVideoEffects);

  veHeaderLayout->addStretch();

  btnAddVideoEffect = new QPushButton();
  btnAddVideoEffect->setIcon(add_effect_icon);
  btnAddVideoEffect->setCursor(Qt::PointingHandCursor);
  connect(btnAddVideoEffect, SIGNAL(clicked(bool)), this, SLOT(video_effect_click()));
  veHeaderLayout->addWidget(btnAddVideoEffect);

  btnAddVideoTransition = new QPushButton();
  btnAddVideoTransition->setIcon(add_transition_icon);
  btnAddVideoTransition->setCursor(Qt::PointingHandCursor);
  connect(btnAddVideoTransition, SIGNAL(clicked(bool)), this, SLOT(video_transition_click()));
  veHeaderLayout->addWidget(btnAddVideoTransition);

  vcontainerLayout->addWidget(veHeader);

  video_effect_area = new QWidget();
  video_effect_layout = new QVBoxLayout(video_effect_area);
  video_effect_layout->setSpacing(4);
  video_effect_layout->setContentsMargins(4, 4, 4, 4);
  video_effect_layout->addStretch();

  vcontainerLayout->addWidget(video_effect_area);
  vcontainerLayout->addStretch();

  effects_area_layout->addWidget(vcontainer);

  acontainer = new QWidget();
  QVBoxLayout* acontainerLayout = new QVBoxLayout(acontainer);
  acontainerLayout->setSpacing(0);
  acontainerLayout->setMargin(0);
  QWidget* aeHeader = new QWidget();
  aeHeader->setObjectName(QStringLiteral("aeHeader"));

  QHBoxLayout* aeHeaderLayout = new QHBoxLayout(aeHeader);
  aeHeaderLayout->setContentsMargins(8, 4, 8, 4);
  aeHeaderLayout->setSpacing(6);

  lblAudioEffects = new QLabel();
  lblAudioEffects->setObjectName(QStringLiteral("effectsSectionLabel"));
  lblAudioEffects->setFont(font);
  aeHeaderLayout->addWidget(lblAudioEffects);

  aeHeaderLayout->addStretch();

  btnAddAudioEffect = new QPushButton();
  btnAddAudioEffect->setIcon(add_effect_icon);
  btnAddAudioEffect->setCursor(Qt::PointingHandCursor);
  connect(btnAddAudioEffect, SIGNAL(clicked(bool)), this, SLOT(audio_effect_click()));
  aeHeaderLayout->addWidget(btnAddAudioEffect);

  btnAddAudioTransition = new QPushButton();
  btnAddAudioTransition->setIcon(add_transition_icon);
  btnAddAudioTransition->setCursor(Qt::PointingHandCursor);
  connect(btnAddAudioTransition, SIGNAL(clicked(bool)), this, SLOT(audio_transition_click()));
  aeHeaderLayout->addWidget(btnAddAudioTransition);

  acontainerLayout->addWidget(aeHeader);

  audio_effect_area = new QWidget();
  audio_effect_layout = new QVBoxLayout(audio_effect_area);
  audio_effect_layout->setSpacing(4);
  audio_effect_layout->setContentsMargins(4, 4, 4, 4);
  audio_effect_layout->addStretch();

  acontainerLayout->addWidget(audio_effect_area);
  acontainerLayout->addStretch();

  effects_area_layout->addWidget(acontainer);

  emptyHint = new QLabel();
  emptyHint->setObjectName(QStringLiteral("effectsEmptyHint"));
  emptyHint->setAlignment(Qt::AlignCenter);
  emptyHint->setWordWrap(true);
  effects_area_layout->addWidget(emptyHint);

  effects_area_layout->addStretch();

  scrollAreaLayout->addWidget(effects_area);

  scrollArea->setWidget(scrollAreaWidgetContents);
  splitter->addWidget(scrollArea);

  QWidget* keyframeArea = new QWidget();

  QSizePolicy keyframe_sp;
  keyframe_sp.setHorizontalPolicy(QSizePolicy::Minimum);
  keyframe_sp.setVerticalPolicy(QSizePolicy::Preferred);
  keyframe_sp.setHorizontalStretch(1);
  keyframeArea->setSizePolicy(keyframe_sp);

  QVBoxLayout* keyframeAreaLayout = new QVBoxLayout(keyframeArea);
  keyframeAreaLayout->setSpacing(0);
  keyframeAreaLayout->setMargin(0);

  headers = new TimelineHeader();
  keyframeAreaLayout->addWidget(headers);

  QWidget* keyframeCenterWidget = new QWidget();

  QHBoxLayout* keyframeCenterLayout = new QHBoxLayout(keyframeCenterWidget);
  keyframeCenterLayout->setSpacing(0);
  keyframeCenterLayout->setMargin(0);

  keyframeView = new KeyframeView();

  keyframeCenterLayout->addWidget(keyframeView);

  verticalScrollBar = new QScrollBar();
  verticalScrollBar->setOrientation(Qt::Vertical);

  keyframeCenterLayout->addWidget(verticalScrollBar);


  keyframeAreaLayout->addWidget(keyframeCenterWidget);

  horizontalScrollBar = new ResizableScrollBar();
  horizontalScrollBar->setOrientation(Qt::Horizontal);

  keyframeAreaLayout->addWidget(horizontalScrollBar);

  splitter->addWidget(keyframeArea);

  hlayout->addWidget(splitter);

  setWidget(contents);
}

void EffectControls::Retranslate() {
  panel_name = tr("Effects: ");

  btnAddVideoEffect->setText(tr("Add Effect"));
  btnAddVideoEffect->setToolTip(tr("Add Video Effect"));
  lblVideoEffects->setText(tr("VIDEO EFFECTS"));
  btnAddVideoTransition->setText(tr("Add Transition"));
  btnAddVideoTransition->setToolTip(tr("Add Video Transition"));
  btnAddAudioEffect->setText(tr("Add Effect"));
  btnAddAudioEffect->setToolTip(tr("Add Audio Effect"));
  lblAudioEffects->setText(tr("AUDIO EFFECTS"));
  btnAddAudioTransition->setText(tr("Add Transition"));
  btnAddAudioTransition->setToolTip(tr("Add Audio Transition"));
  emptyHint->setText(tr("Select a clip to edit its effects."));

  UpdateTitle();
}

void EffectControls::LoadLayoutState(const QByteArray &data)
{
  splitter->restoreState(data);
}

QByteArray EffectControls::SaveLayoutState()
{
  return splitter->saveState();
}

void EffectControls::update_scrollbar() {
  verticalScrollBar->setMaximum(qMax(0, effects_area->height() - keyframeView->height() - headers->height()));
  verticalScrollBar->setPageStep(verticalScrollBar->height());
}

void EffectControls::queue_post_update() {
  keyframeView->update();
  update_scrollbar();
}

void EffectControls::effects_area_context_menu() {
  Menu menu(this);

  olive::MenuHelper.create_effect_paste_action(&menu);

  menu.exec(QCursor::pos());
}

void EffectControls::DeleteEffect(ComboAction* ca, Effect* effect_ref) {
  if (effect_ref->meta->type == EFFECT_TYPE_EFFECT) {

    ca->append(new EffectDeleteCommand(effect_ref));

  } else if (effect_ref->meta->type == EFFECT_TYPE_TRANSITION) {

    // Retrieve shared ptr for this transition

    Clip* attached_clip = effect_ref->parent_clip;

    TransitionPtr t = nullptr;

    if (attached_clip->opening_transition.get() == effect_ref) {

      t = attached_clip->opening_transition;

    } else if (attached_clip->closing_transition.get() == effect_ref) {

      t = attached_clip->closing_transition;

    }

    if (t == nullptr) {

      qWarning() << "Failed to delete transition, couldn't find clip link.";

    } else {

      ca->append(new DeleteTransitionCommand(t));

    }

  }
}

void EffectControls::DeleteSelectedEffects() {
  ComboAction* ca = new ComboAction();

  for (int i=0;i<open_effects_.size();i++) {
    if (open_effects_.at(i)->IsSelected()) {
      DeleteEffect(ca, open_effects_.at(i)->GetEffect());
    }
  }

  if (ca->hasActions()) {
    olive::UndoStack.push(ca);
    update_ui(true);
  } else {
    delete ca;
  }
}

void EffectControls::Reload() {
  Clear(false);
  Load();
}

void EffectControls::SetClips()
{
  Clear(true);

  if (olive::ActiveSequence == nullptr) {
    selected_clips_.clear();
  } else {
    // replace clip vector
    selected_clips_ = olive::ActiveSequence->SelectedClips(false);

    Load();
  }
}

void EffectControls::Load() {
  bool graph_editor_row_is_still_active = false;

  // load in new clips
  for (int i=0;i<selected_clips_.size();i++) {
    Clip* c = selected_clips_.at(i);

    QVBoxLayout* layout;

    if (c->track() < 0) {
      olive::ui::FluidMotion::Show(vcontainer);
      layout = video_effect_layout;
    } else {
      olive::ui::FluidMotion::Show(acontainer);
      layout = audio_effect_layout;
    }

    // Create a list of the effects we'll open
    QVector<Effect*> effects_to_open;

    // Determine based on the current selections whether to load all effects or just the transitions
    bool whole_clip_is_selected = c->IsSelected();

    if (whole_clip_is_selected) {
      for (int j=0;j<c->effects.size();j++) {
        effects_to_open.append(c->effects.at(j).get());
      }
    }
    if (c->opening_transition != nullptr
        && (whole_clip_is_selected || c->sequence->IsTransitionSelected(c->opening_transition.get()))) {
      effects_to_open.append(c->opening_transition.get());
    }
    if (c->closing_transition != nullptr
        && (whole_clip_is_selected || c->sequence->IsTransitionSelected(c->closing_transition.get()))) {
      effects_to_open.append(c->closing_transition.get());
    }

    for (int j=0;j<effects_to_open.size();j++) {

      // Check if we've already opened an effect of this type before
      bool already_opened = false;
      for (int k=0;k<open_effects_.size();k++) {
        if (open_effects_.at(k)->GetEffect()->meta == effects_to_open.at(j)->meta
            && !open_effects_.at(k)->IsAttachedToClip(c)) {

          open_effects_.at(k)->AddAdditionalEffect(effects_to_open.at(j));

          already_opened = true;

          break;
        }
      }

      if (!already_opened) {
        open_effect(layout, effects_to_open.at(j));
      }

      // Check if one of the open effects contains the row currently active in the graph editor. If not, we'll have
      // to clear the graph editor later.
      if (!graph_editor_row_is_still_active) {
        for (int k=0;k<effects_to_open.at(j)->row_count();k++) {
          EffectRow* row = effects_to_open.at(j)->row(k);
          if (row == panel_graph_editor->get_row()) {
            graph_editor_row_is_still_active = true;
            break;
          }
        }
      }
    }
  }

  keyframeView->SetEffects(open_effects_);

  if (selected_clips_.size() > 0) {
    keyframeView->setEnabled(true);

    olive::ui::FluidMotion::Show(headers);

    QTimer::singleShot(50, this, SLOT(queue_post_update()));
  }

  // If the graph editor's currently active row is not part of the current effects, clear it
  if (!graph_editor_row_is_still_active) {
    panel_graph_editor->set_row(nullptr);
  }

  if (selected_clips_.isEmpty()) {
    olive::ui::FluidMotion::Show(emptyHint);
  } else {
    olive::ui::FluidMotion::Hide(emptyHint);
  }

  UpdateTitle();
  update_keyframes();
}

void EffectControls::video_effect_click() {
  show_effect_menu(EFFECT_TYPE_EFFECT, EFFECT_TYPE_VIDEO);
}

void EffectControls::audio_effect_click() {
  show_effect_menu(EFFECT_TYPE_EFFECT, EFFECT_TYPE_AUDIO);
}

void EffectControls::video_transition_click() {
  show_effect_menu(EFFECT_TYPE_TRANSITION, EFFECT_TYPE_VIDEO);
}

void EffectControls::audio_transition_click() {
  show_effect_menu(EFFECT_TYPE_TRANSITION, EFFECT_TYPE_AUDIO);
}

void EffectControls::resizeEvent(QResizeEvent*) {
  update_scrollbar();
}

bool EffectControls::is_focused() {
  if (this->hasFocus()) return true;

  for (int i=0;i<open_effects_.size();i++) {
    if (open_effects_.at(i)->IsFocused()) {
      return true;
    }
  }

  return false;
}

EffectsArea::EffectsArea(QWidget* parent) :
  QWidget(parent),
  scroll_motion_(nullptr)
{}

void EffectsArea::resizeEvent(QResizeEvent *)
{
  parent_widget->setMinimumWidth(sizeHint().width());
}

void EffectsArea::receive_wheel_event(QWheelEvent *e) {
  if (e == nullptr || parent_widget == nullptr) {
    return;
  }
  QScrollBar* bar = parent_widget->verticalScrollBar();
  if (bar == nullptr) {
    return;
  }
  if (scroll_motion_ == nullptr) {
    scroll_motion_ = new olive::ui::SmoothScroll(bar, this);
  }
  int delta = e->angleDelta().y();
  if (delta == 0) {
    delta = -e->angleDelta().x();
  }
  if (delta != 0) {
    const int amount = qRound(double(bar->singleStep()) * double(delta) / -120.0
                              * olive::ui::ScrollWheelSensitivity());
    scroll_motion_->ScrollBy(amount);
    e->accept();
  } else {
    e->ignore();
  }
}
