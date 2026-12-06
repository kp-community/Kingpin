@rem Builds the release zip: package.cmd URL   (URL = where this release's source is published)
@rem See tools\package.py for the contents.
@if "%~1"=="" (echo usage: package.cmd SOURCE-URL 1>&2 & exit /b 1)
@python "%~dp0package.py" --source-url "%~1"
