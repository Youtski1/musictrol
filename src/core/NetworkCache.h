#pragma once

#include <QQmlNetworkAccessManagerFactory>

// Сеть для QML (картинки-обложки) с дисковым кэшем: одна и та же обложка
// скачивается один раз, в том числе между запусками программы.
// Обложки YouTube по адресу не меняются, поэтому берём их из кэша без перепроверки.
class CachingNetworkFactory : public QQmlNetworkAccessManagerFactory
{
public:
    QNetworkAccessManager *create(QObject *parent) override;
};
