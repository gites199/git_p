
#include <QApplication>
#include <QWidget>
#include <QPushButton>
#include <QLabel>
#include <QVBoxLayout>
#include <QFileDialog>
#include <QMessageBox>
#include <QProgressBar>
#include <QFile>
#include <QFileInfo>
#include <QTcpServer>
#include <QTcpSocket>
#include <QNetworkInterface>
#include <QInputDialog>
#include <QLineEdit>
#include <QHostAddress>
#include <QByteArray>

class GitesTransfer : public QWidget {
    Q_OBJECT

public:
    GitesTransfer(QWidget *parent = nullptr) : QWidget(parent) {
        setWindowTitle("GITES Transfer");
        resize(600, 450);

        setStyleSheet(R"(
            QWidget {
                background: #151922;
                color: white;
                font-family: Arial;
            }
            QLabel#title {
                font-size: 28px;
                font-weight: bold;
                color: #60a5fa;
            }
            QPushButton {
                background: #2563eb;
                color: white;
                border: none;
                padding: 13px;
                border-radius: 8px;
                font-size: 15px;
            }
            QPushButton:hover {
                background: #1d4ed8;
            }
            QProgressBar {
                border: 1px solid #444;
                border-radius: 6px;
                text-align: center;
                height: 22px;
            }
            QProgressBar::chunk {
                background: #16a34a;
            }
        )");

        auto *layout = new QVBoxLayout(this);

        auto *title = new QLabel("GITES TRANSFER");
        title->setObjectName("title");
        title->setAlignment(Qt::AlignCenter);

        ipLabel = new QLabel("Твой IP: " + localIP() + "\nПорт: 45454");
        ipLabel->setAlignment(Qt::AlignCenter);

        fileLabel = new QLabel("Файл не выбран");
        fileLabel->setAlignment(Qt::AlignCenter);
        fileLabel->setWordWrap(true);

        auto *choose = new QPushButton("Выбрать файл");
        auto *send = new QPushButton("Отправить файл");
        auto *receive = new QPushButton("Запустить приём");

        progress = new QProgressBar;
        progress->setValue(0);

        status = new QLabel("Готов к работе");
        status->setAlignment(Qt::AlignCenter);

        layout->addWidget(title);
        layout->addWidget(ipLabel);
        layout->addWidget(choose);
        layout->addWidget(fileLabel);
        layout->addWidget(send);
        layout->addWidget(receive);
        layout->addWidget(progress);
        layout->addWidget(status);

        // КНОПКА ВЫБОРА ФАЙЛА
        connect(choose, &QPushButton::clicked, this, [this]() {
            selectedFile = QFileDialog::getOpenFileName(
                this, "Выбрать файл"
            );

            if (!selectedFile.isEmpty()) {
                QFileInfo info(selectedFile);
                fileLabel->setText(info.fileName());
                status->setText("Файл выбран");
            }
        });

        // КНОПКА ПРИЁМА
        connect(receive, &QPushButton::clicked,
                this, [this]() {
            startServer();
        });

        // КНОПКА ОТПРАВКИ
        connect(send, &QPushButton::clicked,
                this, [this]() {
            if (selectedFile.isEmpty()) {
                QMessageBox::warning(
                    this, "Ошибка",
                    "Сначала выбери файл!"
                );
                return;
            }

            bool ok = false;

            QString address = QInputDialog::getText(
                this,
                "Отправка файла",
                "IP второго компьютера:",
                QLineEdit::Normal,
                "",
                &ok
            );

            if (ok && !address.trimmed().isEmpty()) {
                sendFile(address.trimmed());
            }
        });
    }

private:
    QLabel *fileLabel;
    QLabel *status;
    QLabel *ipLabel;
    QProgressBar *progress;

    QString selectedFile;

    QTcpServer *server = nullptr;
    QTcpSocket *socket = nullptr;
    QFile *incoming = nullptr;

    QByteArray receiveBuffer;
    bool headerParsed = false;

    qint64 totalSize = 0;
    qint64 received = 0;

    QString localIP() {
        for (const auto &iface :
             QNetworkInterface::allInterfaces()) {

            if (!(iface.flags() & QNetworkInterface::IsUp))
                continue;

            if (!(iface.flags() & QNetworkInterface::IsRunning))
                continue;

            for (const auto &entry : iface.addressEntries()) {
                QHostAddress address = entry.ip();

                if (address.protocol() ==
                    QAbstractSocket::IPv4Protocol &&
                    !address.isLoopback()) {
                    return address.toString();
                }
            }
        }

        return "IP не найден";
    }

    void startServer() {
        if (server) {
            status->setText("Приём уже запущен");
            return;
        }

        server = new QTcpServer(this);

        connect(server, &QTcpServer::newConnection,
                this, [this]() {

            if (socket) {
                QTcpSocket *extra =
                    server->nextPendingConnection();
                extra->disconnectFromHost();
                extra->deleteLater();
                return;
            }

            socket = server->nextPendingConnection();

            receiveBuffer.clear();
            headerParsed = false;
            received = 0;
            totalSize = 0;

            status->setText("Компьютер подключился");

            connect(socket, &QTcpSocket::readyRead,
                    this, [this]() {
                processReceivedData();
            });

            connect(socket, &QTcpSocket::disconnected,
                    this, [this]() {
                if (incoming) {
                    incoming->close();
                    incoming->deleteLater();
                    incoming = nullptr;
                }

                if (received < totalSize && totalSize > 0) {
                    status->setText("Передача прервана");
                }

                socket->deleteLater();
                socket = nullptr;
            });
        });

        if (!server->listen(
                QHostAddress::AnyIPv4, 45454)) {

            QMessageBox::warning(
                this, "Ошибка",
                "Не удалось запустить приём на порту 45454"
            );

            server->deleteLater();
            server = nullptr;
            return;
        }

        status->setText("Ожидание файла...");
    }

    void processReceivedData() {
        if (!socket)
            return;

        receiveBuffer += socket->readAll();

        if (!headerParsed) {
            int split = receiveBuffer.indexOf('\n');

            if (split < 0)
                return;

            QByteArray line = receiveBuffer.left(split);
            receiveBuffer.remove(0, split + 1);

            int separator = line.lastIndexOf('|');

            if (separator < 0) {
                socket->disconnectFromHost();
                return;
            }

            QString name =
                QString::fromUtf8(line.left(separator));

            bool ok = false;

            totalSize =
                line.mid(separator + 1).toLongLong(&ok);

            if (!ok || totalSize < 0 ||
                totalSize > 1024LL * 1024 * 1024) {
                socket->disconnectFromHost();
                return;
            }

            QString path = QFileDialog::getSaveFileName(
                this,
                "Сохранить файл",
                name
            );

            if (path.isEmpty()) {
                status->setText("Приём отменён");
                socket->disconnectFromHost();
                return;
            }

            incoming = new QFile(path, this);

            if (!incoming->open(QIODevice::WriteOnly)) {
                QMessageBox::warning(
                    this, "Ошибка",
                    "Не удалось создать файл"
                );

                incoming->deleteLater();
                incoming = nullptr;
                socket->disconnectFromHost();
                return;
            }

            headerParsed = true;
            status->setText("Получение файла...");
        }

        if (!incoming)
            return;

        qint64 remaining = totalSize - received;
        qint64 amount = qMin(
            remaining,
            qint64(receiveBuffer.size())
        );

        if (amount > 0) {
            qint64 written = incoming->write(
                receiveBuffer.constData(), amount
            );

            if (written != amount) {
                status->setText("Ошибка записи файла");
                socket->disconnectFromHost();
                return;
            }

            received += written;
            receiveBuffer.remove(0, int(written));

            progress->setValue(
                totalSize == 0 ? 100 :
                int(received * 100 / totalSize)
            );
        }

        if (received >= totalSize) {
            incoming->close();
            incoming->deleteLater();
            incoming = nullptr;

            progress->setValue(100);
            status->setText("Файл успешно получен!");

            socket->disconnectFromHost();
        }
    }

    void sendFile(const QString &address) {
        QFile file(selectedFile);

        if (!file.open(QIODevice::ReadOnly)) {
            QMessageBox::warning(
                this, "Ошибка",
                "Не удалось открыть файл"
            );
            return;
        }

        QByteArray payload = file.readAll();
        file.close();

        QFileInfo info(selectedFile);

        QByteArray header =
            info.fileName().toUtf8() + "|" +
            QByteArray::number(payload.size()) + "\n";

        QTcpSocket *sender = new QTcpSocket(this);

        status->setText("Подключение к " + address + "...");
        progress->setValue(0);

        connect(sender, &QTcpSocket::connected,
                this, [this, sender, header, payload]() {

            sender->write(header);
            sender->write(payload);

            progress->setValue(100);
            status->setText("Файл отправлен");
        });

        connect(sender, &QTcpSocket::errorOccurred,
                this, [this, sender](QAbstractSocket::SocketError) {

            status->setText(
                "Ошибка: " + sender->errorString()
            );
        });

        sender->connectToHost(address, 45454);
    }
};

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);

    GitesTransfer window;
    window.show();

    return app.exec();
}

#include "main.moc"

