#pragma once
#include <QWidget>
#include <QPointer>
#include <QVariantMap>
#include <atomic>
#include <memory>
#include <functional>
#include "runtime/file_statistics.h"
class SelectableLabel;
class TextInput;
class AppDialog;
class QAction;
class CheckBox;
class OptionSelect;
class FilePropertiesPage final : public QWidget {
public:
  explicit FilePropertiesPage(QWidget *parent=nullptr);
  static void open(QWidget *host,const QStringList &paths,bool confirmedImageFiles=false);
  void setPaths(const QStringList &,bool confirmedImageFiles=false);
protected:
  void resizeEvent(QResizeEvent *) override;
private:
  void updateSelectionName();
  void prepareShortcut(const QString &path);
  void commitShortcut(std::function<void(bool)> complete);
  void openShortcutLocation(QWidget *host);
  void prepareShare(const QString &path);
  void commitShare(std::function<void(bool)> complete);
  QString m_selectionName;
  bool m_showDimensions=false;
  FileStatistics *m_statistics;
  SelectableLabel *m_name;
  SelectableLabel *m_files,*m_folders,*m_size,*m_allocated,*m_dimensions;
  TextInput *m_shortcutTarget=nullptr,*m_shortcutWorking=nullptr;
  QPointer<AppDialog> m_dialog;
  QPointer<QAction> m_openLocation;
  QString m_shortcutPath;
  QVariantMap m_shortcutOriginal;
  std::shared_ptr<std::atomic_bool> m_shortcutRequest;
  quint64 m_shortcutGeneration=0;
  bool m_shortcutLoading=false;
  QPointer<QWidget> m_shareControls;
  CheckBox *m_shareEnabled=nullptr;
  OptionSelect *m_sharePermission=nullptr;
  QString m_sharePath;
  QVariantMap m_shareOriginal;
  std::shared_ptr<std::atomic_bool> m_shareRequest;
  quint64 m_shareGeneration=0;
};
