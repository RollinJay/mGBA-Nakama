/* SPDX-License-Identifier: MIT
 * Part of netplay-servers. */
#pragma once

#include "ServerList.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QTreeWidget;

namespace NetplayServers {

/* The servers and the matchmaking settings: choose a server, add one, remove one, take
 * one from a friend's file; and the player's region and how far a search goes. */
class ServerListDialog : public QDialog {
	Q_OBJECT

public:
	explicit ServerListDialog(ServerList*, QWidget* parent = nullptr);

	/* A box of the regions, for this dialog and the hosting window. */
	static void fillRegions(QComboBox*);

private:
	void fill();
	void updateButtons();
	QString current() const;
	void use();
	void edit(const ServerEntry& server);
	void removeCurrent();
	void import();

	ServerList* m_list;
	QTreeWidget* m_tree;
	QCheckBox* m_automatic;
	QLabel* m_notice;
	QComboBox* m_region;
	QComboBox* m_search;
	QPushButton* m_use;
	QPushButton* m_edit;
	QPushButton* m_remove;
	bool m_filling = false;
};

}
