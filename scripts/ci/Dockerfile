# CI image with every build dependency (01-architecture §9), optional: without it each Bitbucket
# step installs what it needs on plain debian:forky-slim (scripts/ci/install-deps.sh).
#
# Build from the repository root and push to a registry the pipeline can pull from, then change
# the one `image:` line of bitbucket-pipelines.yml:
#   docker build -f scripts/ci/Dockerfile -t <registry>/hydridae-ci:<date> .
FROM debian:forky-slim

COPY scripts/ci/install-deps.sh /tmp/install-deps.sh
RUN /tmp/install-deps.sh all \
    && rm -rf /var/lib/apt/lists/* /tmp/install-deps.sh
