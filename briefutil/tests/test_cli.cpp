#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QProcessEnvironment>
#include <QStringList>
#include <QTemporaryDir>

#include <algorithm>
#include <cstdlib>
#include <cstdio>

#ifndef BRIEFUTIL_CLI_PATH
#error "BRIEFUTIL_CLI_PATH must point at the briefutil_cli executable"
#endif

static void require(bool condition, const char* message)
{
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}

static int run_cli(
    const QStringList& args,
    const QString&     template_dir,
    const QString&     output_dir,
    QString*           standard_error  = nullptr,
    QString*           standard_output = nullptr,
    const QByteArray&  standard_input  = {})
{
    QProcess process;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("BRIEFUTIL_TEMPLATE_DIR", template_dir);
    env.insert("BRIEFUTIL_OUTPUT_DIR", output_dir);
    process.setProcessEnvironment(env);
    process.start(QString::fromUtf8(BRIEFUTIL_CLI_PATH), args);
    if (!standard_input.isEmpty()) {
        require(process.write(standard_input) == standard_input.size(), "could not send CLI input");
    }
    process.closeWriteChannel();
    if (!process.waitForFinished(30000)) {
        process.kill();
        process.waitForFinished();
        return -1;
    }
    if (standard_error) {
        *standard_error = QString::fromUtf8(process.readAllStandardError());
    }
    if (standard_output) {
        *standard_output = QString::fromUtf8(process.readAllStandardOutput());
    }
    return process.exitCode();
}

static void check_letter_inputs(const QTemporaryDir& root)
{
    const QString template_dir = root.filePath("letter-templates");
    const QString output_dir   = root.filePath("letter-inputs");
    for (const char* option : {
             "--to-file", "--body-file", "--profile", "--profile-path",
             "--template-dir", "--output", "--output-dir" })
    {
        QStringList args{ option, "" };
        if (args.first() != "--to-file") {
            args << "--to" << "A";
        }
        QString error;
        require(run_cli(args, template_dir, output_dir, &error) == 2 && error.contains(option),
            "an empty path or profile argument must not select a default");
    }

    const QByteArray truncated = "M\xc3";
    QFile input(root.filePath("truncated.txt"));
    require(input.open(QIODevice::WriteOnly), "could not create invalid UTF-8 input");
    require(input.write(truncated) == truncated.size(), "could not write invalid UTF-8 input");
    input.close();
    require(run_cli({ "--to-file", input.fileName() }, template_dir, output_dir) == 2,
        "invalid recipient file must fail");
    const QStringList bad_body{ "--to", "A", "--body-file", input.fileName() };
    require(run_cli(bad_body, template_dir, output_dir) == 2,
        "invalid body file must fail");
    require(run_cli({}, template_dir, output_dir, nullptr, nullptr, truncated) == 2,
        "invalid piped recipient must fail");
    require(!QDir(output_dir).exists(), "invalid inputs must not publish a letter");

    const QStringList blanks{
        "--to", "", "--subject", "", "--body", "", "--font-sans", "", "--font-mono", "",
    };
    require(run_cli(blanks, template_dir, output_dir) == 0,
        "explicit blank text and bundled font defaults should be accepted");
    const QStringList piped{ "--subject", "Piped" };
    const QByteArray recipient = "M\xc3\xbcller\nBerlin";
    require(run_cli(piped, template_dir, output_dir, nullptr, nullptr, recipient) == 0,
        "a piped UTF-8 recipient should be accepted");
}

#if defined(Q_OS_LINUX)
static void check_default_template_dir(const QTemporaryDir& root)
{
    const QString data_home = root.filePath("data");
    auto env = QProcessEnvironment::systemEnvironment();
    env.remove("BRIEFUTIL_TEMPLATE_DIR");
    env.insert("XDG_DATA_HOME", data_home);
    QProcess process;
    process.setProcessEnvironment(env);
    process.start(QString::fromUtf8(BRIEFUTIL_CLI_PATH),
        { "--to", "A", "--output", root.filePath("default-profile.pdf") });
    require(process.waitForFinished(30000) && process.exitCode() == 0,
        "CLI should seed profiles in a fresh data directory");
    require(QFile::exists(QDir(data_home).filePath("briefutil/templates/Max Mustermann.json")),
        "CLI and desktop should share the default template directory");
}
#endif

// Two briefutil processes racing for one --output must serialize: exactly one
// publishes and the loser is refused, the published PDF is whole, and neither
// leaves working state behind. Staging inside a briefutil-owned directory is
// what makes the run's own leftovers reclaimable without touching anything the
// user owns, and it must not cost this property.
static bool concurrent_publication_serializes(const QString& template_dir, const QDir& output_dir)
{
    const QString output_path = output_dir.filePath("race.pdf");
    const QStringList args    = {
        "--to",      "Ioannis Makris\\nAm Zirkus 3\\n10117 Berlin",
        "--subject", "Concurrent Publication",
        "--body",    "Two runs, one target.",
        "--output",  output_path,
    };

    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("BRIEFUTIL_TEMPLATE_DIR", template_dir);
    env.insert("BRIEFUTIL_OUTPUT_DIR", output_dir.absolutePath());

    QProcess first;
    QProcess second;
    for (QProcess* process : { &first, &second }) {
        process->setProcessEnvironment(env);
        process->start(QString::fromUtf8(BRIEFUTIL_CLI_PATH), args);
    }
    for (QProcess* process : { &first, &second }) {
        if (!process->waitForFinished(60000)) {
            process->kill();
            process->waitForFinished();
            std::fprintf(stderr, "FAIL: a concurrent CLI run did not finish\n");
            return false;
        }
    }

    const int published = std::min(first.exitCode(), second.exitCode());
    const int refused   = std::max(first.exitCode(), second.exitCode());
    if (published != 0 || refused != 2) {
        std::fprintf(
            stderr,
            "FAIL: concurrent runs on one --output gave exit codes %d and %d\n",
            first.exitCode(),
            second.exitCode());
        return false;
    }

    QFile output(output_path);
    if (!output.open(QIODevice::ReadOnly)) {
        std::fprintf(stderr, "FAIL: concurrent runs published no PDF\n");
        return false;
    }
    const QByteArray bytes = output.readAll();
    if (!bytes.startsWith("%PDF") || !bytes.trimmed().endsWith("%%EOF")) {
        std::fprintf(stderr, "FAIL: the concurrently published PDF is not complete\n");
        return false;
    }

    const auto leftovers = output_dir.entryList(
        QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot);
    for (const auto& entry : leftovers) {
        if (entry.startsWith('.')) {
            std::fprintf(
                stderr,
                "FAIL: concurrent runs left working state behind: %s\n",
                entry.toUtf8().constData());
            return false;
        }
    }
    return true;
}

int main(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);
    QTemporaryDir root;
    require(root.isValid(), "could not create temporary directory");

    const QString template_dir = root.filePath("templates");
    const QString output_dir   = root.filePath("output");
    QDir().mkpath(template_dir);

    check_letter_inputs(root);
#if defined(Q_OS_LINUX)
    check_default_template_dir(root);
#endif

    QString standard_output;
    int exit_code = run_cli(
        {
            "--to",
            "Ioannis Makris\\nAm Zirkus 3\\n10117 Berlin",
            "--subject",
            "CLI Test",
            "--body",
            "Hello from the CLI test.",
        },
        template_dir,
        output_dir,
        nullptr,
        &standard_output);
    require(exit_code == 0, "CLI smoke should exit successfully");
    require(
        standard_output.trimmed().split('\n', Qt::SkipEmptyParts).size() == 1,
        "CLI smoke should print exactly one generated path");
    require(
        standard_output.trimmed().startsWith(output_dir),
        "CLI smoke stdout path should be inside BRIEFUTIL_OUTPUT_DIR");
    require(
        standard_output.trimmed().endsWith(".pdf", Qt::CaseInsensitive),
        "CLI smoke stdout path should point at a PDF");
    require(
        QFile::exists(standard_output.trimmed()),
        "CLI smoke stdout path should exist");
    require(
        !QDir(output_dir).entryList({ "*.pdf" }, QDir::Files).isEmpty(),
        "CLI smoke should write a PDF into BRIEFUTIL_OUTPUT_DIR");

    const QString unicode_output = root.filePath(
        QString::fromUtf8("M\xc3\xa4rz Pr\xc3\xbc" "fung.pdf"));
    exit_code = run_cli(
        {
            "--to",
            "Ioannis Makris\\nAm Zirkus 3\\n10117 Berlin",
            "--subject",
            QString::fromUtf8("M\xc3\xa4rz Pr\xc3\xbc" "fung"),
            "--output",
            unicode_output,
        },
        template_dir,
        output_dir);
    require(exit_code == 0, "CLI should accept Unicode argument values");
    require(
        QFile::exists(unicode_output),
        "CLI should write to the exact Unicode --output path");
    exit_code = run_cli(
        {
            "--to",
            "Ioannis Makris",
            "--subject",
            QString::fromUtf8("M\xc3\xa4rz Pr\xc3\xbc" "fung Auto"),
        },
        template_dir,
        output_dir,
        nullptr,
        &standard_output);
    require(exit_code == 0, "CLI should auto-generate Unicode output names");
    require(
        standard_output.trimmed().startsWith(output_dir),
        "CLI Unicode auto stdout path should be inside BRIEFUTIL_OUTPUT_DIR");
    require(
        standard_output.trimmed().split('\n', Qt::SkipEmptyParts).size() == 1,
        "CLI Unicode auto stdout path should be a single line");
    require(
        standard_output.trimmed().endsWith(".pdf", Qt::CaseInsensitive),
        "CLI Unicode auto stdout path should point at a PDF");
    require(
        standard_output.contains(QString::fromUtf8("M\xc3\xa4rz")),
        "CLI Unicode auto stdout path should preserve non-ASCII subject text");
    require(
        QFile::exists(standard_output.trimmed()),
        "CLI Unicode auto stdout path should exist");
    const QString fixed_output = root.filePath("fixed-output.pdf");
    exit_code = run_cli(
        { "--to", "A", "--subject", "Fixed", "--output", fixed_output },
        template_dir,
        output_dir,
        nullptr,
        &standard_output);
    require(exit_code == 0 && QFile::exists(fixed_output),
        "CLI explicit --output should write the requested path");
    require(
        standard_output.trimmed() == fixed_output,
        "CLI should print the generated PDF path on stdout");
    require(
        QFile::exists(standard_output.trimmed()),
        "CLI stdout path should exist");
    QString error;
    const QString empty_recipient_file = root.filePath("empty-recipient.txt");
    QFile file(empty_recipient_file);
    require(file.open(QIODevice::WriteOnly), "could not create empty recipient file");
    file.close();
    exit_code = run_cli(
        { "--to", "A", "--subject", "Fixed", "--output", fixed_output },
        template_dir,
        output_dir);
    require(exit_code == 2, "CLI existing --output should fail without --force");
    exit_code = run_cli(
        { "--to", "A", "--subject", "Fixed", "--output", fixed_output, "--force" },
        template_dir,
        output_dir);
    require(exit_code == 0, "CLI --force should replace an existing --output path");
    const QString conflict_output = root.filePath("conflict-output.pdf");
    exit_code = run_cli(
        { "--to", "A", "--output", conflict_output, "--output-dir", output_dir },
        template_dir,
        output_dir,
        &error);
    require(exit_code == 2, "CLI should reject combined --output and --output-dir");
    require(error.contains("either --output or --output-dir"),
        "combined output options should explain the error");

    exit_code = run_cli({ "--to", "A", "--header-scale", "abc" }, template_dir, output_dir, &error);
    require(exit_code == 2, "invalid numeric option should exit 2");
    require(error.contains("must be a number"), "invalid numeric option should explain the error");
    exit_code = run_cli({ "--to", "A", "--layout", "unknown" }, template_dir, output_dir, &error);
    require(exit_code == 2, "invalid layout should exit 2");
    require(error.contains("--layout must be"), "invalid layout should explain the error");
    exit_code = run_cli({ "--to", "A", "--bogus" }, template_dir, output_dir, &error);
    require(exit_code == 2, "unknown option should exit 2");
    require(error.contains("Unknown option"), "unknown option should explain the error");
    exit_code = run_cli({ "--to", "A", "--body-size" }, template_dir, output_dir, &error);
    require(exit_code == 2, "missing option value should exit 2");
    require(error.contains("requires a value"), "missing option value should explain the error");
    exit_code = run_cli({ "--to", "A", "--body-size", "0" }, template_dir, output_dir, &error);
    require(exit_code == 2, "out-of-range body size should exit 2");
    require(error.contains("between 6 and 24"), "out-of-range body size should explain the limit");
    exit_code = run_cli({ "--to", "A", "--body-leading", "100" }, template_dir, output_dir, &error);
    require(exit_code == 2, "out-of-range body leading should exit 2");
    require(error.contains("between 6 and 36"), "out-of-range body leading should explain the limit");
    exit_code = run_cli({ "--to", "A", "--body-size", "9,5" }, template_dir, output_dir, &error);
    require(exit_code == 2, "comma decimal body size should exit 2");
    require(error.contains("must be a number"), "comma decimal body size should explain the error");
    exit_code = run_cli({ "--to", "A", "--header-scale", "nan" }, template_dir, output_dir, &error);
    require(exit_code == 2, "non-finite scale should exit 2");
    require(error.contains("must be a number"), "non-finite scale should explain the error");
    exit_code = run_cli({ "--to", "A", "--body-scale", "20" }, template_dir, output_dir, &error);
    require(exit_code == 2, "out-of-range body scale should exit 2");
    require(error.contains("between 50 and 200"), "out-of-range body scale should explain the limit");

    exit_code = run_cli({ "--to", "A", "--layout", "DIN_5008_FORM_B" }, template_dir, output_dir);
    require(exit_code == 0, "CLI layout option should accept case-insensitive names");
    exit_code = run_cli({ "--to", "A", "--profile", "Max Mustermann" }, template_dir, output_dir);
    require(exit_code == 0, "CLI should select a known profile id");
    const QString profile_path        = QDir(template_dir).filePath("Max Mustermann.json");
    const QString profile_font_output = root.filePath("profile-path-fonts.pdf");
    require(QFile::exists(profile_path), "seed profile should exist for --profile-path coverage");
    exit_code = run_cli(
        {
            "--to",
            "A",
            "--profile-path",
            profile_path,
            "--output",
            profile_font_output,
            "--body-size",
            "9.5",
            "--body-leading",
            "11.5",
        },
        template_dir,
        output_dir);
    require(exit_code == 0, "CLI should accept exact profile and GUI typography arguments");
    require(QFile::exists(profile_font_output), "CLI exact profile output should exist");
    exit_code = run_cli(
        { "--to", "A", "--profile-path", root.filePath("missing-profile.json") },
        template_dir,
        output_dir,
        &error);
    require(exit_code == 2, "missing --profile-path file should exit 2");
    require(error.contains("Could not load sender profile"),
        "missing --profile-path file should explain the error");
    const QString malformed_profile_path = root.filePath("malformed-profile.json");
    QFile malformed_profile_file(malformed_profile_path);
    require(
        malformed_profile_file.open(QIODevice::WriteOnly),
        "could not create malformed profile file");
    malformed_profile_file.write("{");
    malformed_profile_file.close();
    exit_code = run_cli(
        { "--to", "A", "--profile-path", malformed_profile_path },
        template_dir,
        output_dir,
        &error);
    require(exit_code == 2, "malformed --profile-path file should exit 2");
    require(error.contains("Could not load sender profile"),
        "malformed --profile-path file should explain the error");
    const QString not_a_template_dir = root.filePath("not-a-template-dir");
    QFile not_a_template_dir_file(not_a_template_dir);
    require(
        not_a_template_dir_file.open(QIODevice::WriteOnly),
        "could not create template-dir blocker file");
    not_a_template_dir_file.close();
    const QString exact_profile_output = root.filePath("exact-profile-no-template-init.pdf");
    exit_code = run_cli(
        {
            "--to",
            "A",
            "--profile-path",
            profile_path,
            "--template-dir",
            not_a_template_dir,
            "--output",
            exact_profile_output,
        },
        template_dir,
        output_dir);
    require(
        exit_code == 0 && QFile::exists(exact_profile_output),
        "CLI --profile-path should not require template directory initialization");
    exit_code = run_cli(
        { "--to", "A", "--template-dir", not_a_template_dir },
        template_dir,
        output_dir,
        &error);
    require(exit_code == 1, "CLI should fail when template initialization cannot use a path");
    require(error.contains("Could not initialize template directory"),
        "template initialization failure should explain the error");
    exit_code = run_cli(
        { "--to", "A", "--profile", "Max Mustermann", "--profile-path", profile_path },
        template_dir,
        output_dir,
        &error);
    require(exit_code == 2, "CLI should reject combined --profile and --profile-path");
    require(error.contains("either --profile or --profile-path"),
        "combined profile options should explain the error");
    exit_code = run_cli(
        { "--to", "A", "--to-file", empty_recipient_file },
        template_dir,
        output_dir,
        &error);
    require(exit_code == 2, "CLI should reject combined --to and --to-file");
    require(error.contains("either --to or --to-file"),
        "combined recipient options should explain the error");
    exit_code = run_cli(
        { "--to", "A", "--body", "Inline", "--body-file", empty_recipient_file },
        template_dir,
        output_dir,
        &error);
    require(exit_code == 2, "CLI should reject combined --body and --body-file");
    require(error.contains("either --body or --body-file"),
        "combined body options should explain the error");
    exit_code = run_cli(
        { "--to-file", root.filePath("missing-recipient.txt") },
        template_dir,
        output_dir,
        &error);
    require(exit_code == 2, "CLI should reject missing --to-file paths");
    require(error.contains("Could not read recipient file"),
        "missing recipient file should explain the error");
    exit_code = run_cli(
        { "--to", "A", "--body-file", root.filePath("missing-body.md") },
        template_dir,
        output_dir,
        &error);
    require(exit_code == 2, "CLI should reject missing --body-file paths");
    require(error.contains("Could not read body file"),
        "missing body file should explain the error");
    exit_code = run_cli({ "--to", "A", "--profile", "Does Not Exist" }, template_dir, output_dir);
    require(exit_code == 2, "CLI unknown profile should exit 2");
    exit_code = run_cli({ "--help" }, template_dir, output_dir);
    require(exit_code == 0, "CLI --help should exit 0");

    const QString empty_recipient_output = root.filePath("empty-recipient.pdf");
    exit_code = run_cli(
        { "--to-file", empty_recipient_file, "--output", empty_recipient_output },
        template_dir,
        output_dir,
        &error);
    require(exit_code == 0, "empty explicit recipient file should be accepted");
    require(QFile::exists(empty_recipient_output), "empty recipient output should exist");

    const QDir race_dir(root.filePath("race-output"));
    require(
        QDir().mkpath(race_dir.absolutePath()),
        "could not create the concurrent publication output dir");
    require(
        concurrent_publication_serializes(template_dir, race_dir),
        "two runs on one --output must serialize and publish atomically");

    return 0;
}
