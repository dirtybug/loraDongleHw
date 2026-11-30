FROM kicad/kicad:10.0
USER root
RUN apt-get update && apt-get install -y --no-install-recommends python3-reportlab zip && rm -rf /var/lib/apt/lists/*
RUN mkdir -p /root/.config/kicad/10.0 && cp /usr/share/kicad/template/*-lib-table /root/.config/kicad/10.0/
WORKDIR /work
ENTRYPOINT ["bash","ci/export.sh"]
