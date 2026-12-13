(function () {
    "use strict";

    function createSelector(manifest, script) {
        if (!manifest.versions || manifest.versions.length < 2) {
            return;
        }

        var container = document.createElement("div");
        container.id = "documentation-version-selector";
        container.setAttribute("role", "navigation");
        container.setAttribute("aria-label", "Documentation version");

        var label = document.createElement("label");
        label.className = "form-label";
        label.htmlFor = "documentation-version";
        label.textContent = "Version";

        var select = document.createElement("select");
        select.className = "form-select form-select-sm";
        select.id = "documentation-version";
        select.name = "documentation-version";

        manifest.versions.forEach(function (version) {
            var option = document.createElement("option");
            option.value = version.path;
            option.textContent = version.label;
            option.selected = version.id === script.dataset.docVersion;
            select.appendChild(option);
        });

        var requestGeneration = 0;
        select.addEventListener("change", function () {
            var currentGeneration = ++requestGeneration;
            var siteRoot = new URL(".", script.src);
            var versionRoot = new URL(script.dataset.versionRoot, window.location.href);
            var relativePage = window.location.pathname.slice(versionRoot.pathname.length);
            if (!relativePage) {
                relativePage = "docs/00_index.html";
            }

            var destination = new URL(select.value + relativePage, siteRoot);
            fetch(destination.href, { method: "HEAD" })
                .then(function (response) {
                    if (currentGeneration !== requestGeneration) {
                        return;
                    }
                    if (response.ok) {
                        window.location.assign(destination.href);
                    } else {
                        window.location.assign(new URL(select.value, siteRoot).href);
                    }
                })
                .catch(function () {
                    if (currentGeneration !== requestGeneration) {
                        return;
                    }
                    window.location.assign(new URL(select.value, siteRoot).href);
                });
        });

        container.appendChild(label);
        container.appendChild(select);

        var style = document.createElement("style");
        style.textContent =
            "#documentation-version-selector{margin:0.75rem 0 0.25rem;padding:0 0.5rem}" +
            "#documentation-version-selector label{margin-bottom:0.25rem;font-size:0.85rem}" +
            "#documentation-version-selector select{min-width:11rem}" +
            "#titlearea #documentation-version-selector{" +
            "display:flex;align-items:center;gap:0.5rem;padding:0.5rem 0.75rem;" +
            "margin:0;border-top:1px solid #ddd}" +
            "#titlearea #documentation-version-selector label{margin:0}" +
            "#titlearea #documentation-version-selector select{" +
            "height:2rem;padding:0.2rem 1.75rem 0.2rem 0.5rem;border:1px solid #aaa;" +
            "border-radius:0.25rem;background:#fff;color:#222;font:inherit}";
        document.head.appendChild(style);

        function placeSelector() {
            var filter = document.querySelector(".toc form.filter");
            if (filter) {
                filter.parentElement.insertBefore(container, filter.nextSibling);
                return true;
            }
            var doxygenTitle = document.querySelector("#titlearea");
            if (doxygenTitle) {
                doxygenTitle.appendChild(container);
                return true;
            }
            return false;
        }

        if (!placeSelector()) {
            var observer = new MutationObserver(function () {
                if (placeSelector()) {
                    observer.disconnect();
                }
            });
            observer.observe(document.body, { childList: true, subtree: true });
            window.setTimeout(function () {
                if (!container.isConnected) {
                    observer.disconnect();
                    document.body.appendChild(container);
                }
            }, 15000);
        }
    }

    document.addEventListener("DOMContentLoaded", function () {
        var script = document.currentScript;
        if (!script) {
            var scripts = document.querySelectorAll("script[data-doc-version]");
            script = scripts[scripts.length - 1];
        }
        if (!script) {
            return;
        }

        fetch(new URL("versions.json", script.src))
            .then(function (response) {
                if (!response.ok) {
                    throw new Error("Unable to load documentation versions");
                }
                return response.json();
            })
            .then(function (manifest) {
                createSelector(manifest, script);
            })
            .catch(function (error) {
                console.warn(error);
            });
    });
}());
