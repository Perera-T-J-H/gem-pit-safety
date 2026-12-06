//Add status pill and worker panel
import { STATUS_LABEL } from '../util.js';

export default function StatusPill({ status }) {
  return <span className={'pill ' + status.toLowerCase()}>{STATUS_LABEL[status] || status}</span>;
}
