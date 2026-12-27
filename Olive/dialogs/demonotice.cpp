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

#include "demonotice.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QListWidget>
#include <QPushButton>

#include "changelogdialog.h"
#include "global/global.h"
#include "panels/panels.h"
#include "panels/project.h"

DemoNotice::DemoNotice(QWidget *parent) :
  QDialog(parent)
{
  setWindowTitle(tr("Welcome to OlivePLUS"));
  setMinimumWidth(520);

  QVBoxLayout* vlayout = new QVBoxLayout(this);

  QHBoxLayout* intro_layout = new QHBoxLayout();
  intro_layout->setSpacing(18);

  QLabel* icon = new QLabel("<html><head/><body>"
                            "<p><img src=\":/icons/olive-splash.png\" width=\"84\" height=\"82\"/></p>"
                            "</body></html>", this);
  intro_layout->addWidget(icon);

  QLabel* text = new QLabel("<html><head/><body><p>"
                            "<span style=\" font-size:16pt;\">"
                            + tr("Welcome to OlivePLUS")
                            + "</span></p><p>"
                            + tr("Create a project, open a recent project, or start a new sequence.")
                            + "</p></body></html>", this);
  text->setWordWrap(true);
  intro_layout->addWidget(text, 1);
  vlayout->addLayout(intro_layout);

  QHBoxLayout* actions = new QHBoxLayout();
  QPushButton* new_project = new QPushButton(tr("New Project"), this);
  QPushButton* open_project = new QPushButton(tr("Open Project..."), this);
  QPushButton* new_sequence = new QPushButton(tr("New Sequence..."), this);
  actions->addWidget(new_project);
  actions->addWidget(open_project);
  actions->addWidget(new_sequence);
  vlayout->addLayout(actions);

  connect(new_project, &QPushButton::clicked, this, [this]() {
    accept();
    olive::Global->new_project();
  });
  connect(open_project, &QPushButton::clicked, this, [this]() {
    accept();
    olive::Global->OpenProject();
  });
  connect(new_sequence, &QPushButton::clicked, this, [this]() {
    accept();
    panel_project->new_sequence();
  });

  if (!recent_projects.isEmpty()) {
    QLabel* recent_label = new QLabel(tr("Recent Projects"), this);
    vlayout->addWidget(recent_label);

    QListWidget* recent_list = new QListWidget(this);
    for (int i = 0; i < recent_projects.size(); ++i) {
      const QString& path = recent_projects.at(i);
      QListWidgetItem* item = new QListWidgetItem(QFileInfo(path).fileName(), recent_list);
      item->setToolTip(path);
      item->setData(Qt::UserRole, i);
    }
    connect(recent_list, &QListWidget::itemDoubleClicked, this,
            [this](QListWidgetItem* item) {
      const int index = item->data(Qt::UserRole).toInt();
      accept();
      olive::Global->open_recent(index);
    });
    vlayout->addWidget(recent_list, 1);

    QPushButton* open_recent = new QPushButton(tr("Open Selected Project"), this);
    connect(open_recent, &QPushButton::clicked, this, [this, recent_list]() {
      const int row = recent_list->currentRow();
      if (row >= 0) {
        const int index = recent_list->item(row)->data(Qt::UserRole).toInt();
        accept();
        olive::Global->open_recent(index);
      }
    });
    vlayout->addWidget(open_recent);
  }

  QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
  QPushButton* whats_new = buttons->addButton(tr("What's New?"), QDialogButtonBox::ActionRole);
  connect(whats_new, &QPushButton::clicked, this, [this]() {
    ChangelogDialog dialog(this, true);
    dialog.exec();
  });
  connect(buttons, SIGNAL(rejected()), this, SLOT(reject()));
  vlayout->addWidget(buttons);
}
